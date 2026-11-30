#include "cellular.h"
#include "things_cloud.h"   // RESCUE_DEVICE_ID / RESCUE_MQTT_HOST/PORT/USER/PASS
#include "navigation.h"     // navigation_enqueue_command（下行命令统一入口）

#include <HardwareSerial.h>

// ============================================================
// DX-CT511N（合宙 Air 系列）AT 指令 MQTT 流程（完全非阻塞实现）
//   AT → AT+QICSGP(设APN) → AT+NETOPEN(开GPRS)
//      → AT+MCONFIG(clientid,user,pass) → AT+MIPSTART(host,port)
//      → AT+MCONNECT=1,60 → AT+MSUB(topic,0)
// 设计要点（修复“开 4G 屏幕卡死”）：
//   - 全程绝不 delay() / while 死等；每帧只读取串口 FIFO 中已到的字节。
//   - 上电(PWRKEY 拉低)与断电(长按 3s)用定时器状态机驱动，不阻塞主循环。
//   - AT 指令发出后，在后续帧里轮询响应；超时只在“本帧”返回、绝不挂起。
// 模块串口只有 AT 响应与 +MSUB 下行（GPS 走独立串口，不混在一起）。
// ============================================================

static HardwareSerial sCell(2);   // UART2

enum CellState {
    CELL_OFF = 0,        // 未建连 / 等待
    CELL_GPRS,           // 设 APN（QICSGP）
    CELL_NETOPEN,        // 开 GPRS（NETOPEN）
    CELL_CFG,            // MCONFIG
    CELL_CONNECT,        // MIPSTART
    CELL_MCONNECT,       // MCONNECT
    CELL_READY,          // 已连接，可收发
};

// PWRKEY 上电/断电时序（非阻塞）
// PWR_PROBE：开机后先探测模块是否已在运行，避免对已开机的模块盲发脉冲把它关掉。
// PWR_OFF：当前流程不再调用（无手动开关），保留断电能力供将来低功耗模式使用。
enum CellPower { PWR_IDLE = 0, PWR_PROBE, PWR_ON, PWR_OFF };

// 在线探测参数：每 500ms 发一次 AT，最多 4 次（约 2s）；全程无回音即判定未通电。
static const unsigned long PROBE_GAP = 500;
static const int           PROBE_MAX = 4;

// ---- 静态状态 ----
static CellState g_state     = CELL_OFF;
static CellPower g_powerPhase = PWR_IDLE;
static unsigned long g_powerTick = 0;
static volatile bool g_powered = false;   // 模块是否已确认通电（gps_init 会等待它）
static int           g_probeSent = 0;     // 已发出的探测 AT 次数
static volatile bool g_rxAnyByte = false; // 探测窗口内是否收到过任何字节

static char     g_subTopic[64] = {0};
static bool     g_subPending   = false;

// 串口行缓冲（统一解析：下行命令 + AT 响应共用）
static char     g_rxBuf[320]   = {0};
static int      g_rxLen        = 0;

// AT 指令“发-等”状态（非阻塞）
static bool     g_txPending    = false;   // 已发出指令、等待响应中
static int      g_txResult     = 0;       // 0=等待中 1=成功 -1=失败/超时（由 pump 异步置位）
static unsigned long g_awaitStart  = 0;
static unsigned long g_awaitTimeout = 0;
static const char*  g_awaitOkExtra = NULL;  // 额外成功关键字（如 "CONNECT OK"）

static unsigned long g_stepTick = 0;
static const unsigned long STEP_GAP = 800;  // 每步最小间隔，降低刷屏

// ---- 前向声明 ----
static void handle_power(void);
static void cell_uart_pump(void);
static void cell_on_line(const char* line);
static void cell_handle_line(const char* line);
static void cell_tx(const char* cmd, unsigned long timeout, const char* okExtra);
static int  cell_poll_tx(void);
static void advance_state(void);

// ===================== PWRKEY 上电/断电（非阻塞） =====================
static void handle_power(void)
{
#if CELL_PWR_PIN >= 0
    switch (g_powerPhase) {
        case PWR_IDLE:
            break;
        case PWR_PROBE:
            // 模块有回音 → 说明早已在运行，绝不能再按 PWRKEY（会把它关掉）
            if (g_rxAnyByte) {
                g_powerPhase = PWR_IDLE;
                g_powered    = true;
                g_state      = CELL_OFF;
                g_stepTick   = 0;
                Serial.println("[CELL] 探测到模块已在运行，跳过 PWRKEY（避免误关机）");
                break;
            }
            if (millis() - g_powerTick >= PROBE_GAP) {
                g_powerTick = millis();
                if (g_probeSent < PROBE_MAX) {
                    g_probeSent++;
                    sCell.print("AT\r\n");   // 探测帧直接写，不走 cell_tx 状态机
                    Serial.printf("[CELL] 探测模块在线? (AT %d/%d)\n", g_probeSent, PROBE_MAX);
                } else {
                    g_powerPhase = PWR_ON;   // 全程无应答 → 判定未通电，按 PWRKEY 上电
                    g_powerTick  = millis();
                    Serial.println("[CELL] 模块无应答，PWRKEY 上电中");
                }
            }
            break;
        case PWR_ON:
            digitalWrite(CELL_PWR_PIN, LOW);
            if (millis() - g_powerTick >= 1000) {       // 拉低 ~1s 触发开机
                digitalWrite(CELL_PWR_PIN, HIGH);
                g_powerPhase = PWR_IDLE;
                g_powered    = true;
                g_state      = CELL_OFF;                // 从零开始建连
                g_stepTick   = 0;
                Serial.println("[CELL] PWRKEY 上电完成，模块开机");
            }
            break;
        case PWR_OFF:
            digitalWrite(CELL_PWR_PIN, LOW);
            if (millis() - g_powerTick >= 3000) {       // 长按 ~3s 触发关机
                digitalWrite(CELL_PWR_PIN, HIGH);
                g_powerPhase = PWR_IDLE;
                g_powered    = false;
                g_state      = CELL_OFF;
                g_subPending = false;
                g_txPending  = false;
                g_txResult   = 0;
                Serial.println("[CELL] 模块已彻底断电");
            }
            break;
    }
#endif
}

// ===================== 统一串口读取（非阻塞，每帧调用） =====================
// 只消费当前 UART FIFO 中已到的字节；一行收齐后交给 cell_on_line 分发。
static void cell_uart_pump(void)
{
    while (sCell.available()) {
        char c = sCell.read();
        g_rxAnyByte = true;          // 供 PWR_PROBE 判断“模块是否已在运行”
        if (c == '\n' || c == '\r') {
            if (g_rxLen > 0) {
                g_rxBuf[g_rxLen] = 0;
                g_rxLen = 0;
                cell_on_line(g_rxBuf);
            }
        } else if (g_rxLen < (int)sizeof(g_rxBuf) - 1) {
            g_rxBuf[g_rxLen++] = c;
        }
    }
}

// 每行分发：① +MSUB 下行命令 ② 正在等待的 AT 响应
static void cell_on_line(const char* line)
{
    // 1) 下行 MQTT 命令
    if (strstr(line, "+MSUB:") != NULL) {
        cell_handle_line(line);
        return;
    }
    // 2) 正在等待 AT 响应？
    if (g_txPending) {
        if (strstr(line, "ERROR") != NULL) {
            g_txPending = false;
            g_txResult  = -1;
        } else if (strstr(line, "OK")    != NULL ||
                   strstr(line, "ALREADY") != NULL ||
                   (g_awaitOkExtra && strstr(line, g_awaitOkExtra) != NULL)) {
            g_txPending = false;
            g_txResult  = 1;
        }
    }
}

// ---- 解析 +MSUB:"topic",qos,len,payload → navigation_enqueue_command ----
// 兼容 payload 带或不带外层引号；按 len 截断，避免 JSON 内含逗号导致切分错位。
static void cell_handle_line(const char* line)
{
    String s = line;
    int p1 = s.indexOf('"');
    int p2 = (p1 >= 0) ? s.indexOf('"', p1 + 1) : -1;
    if (p1 < 0 || p2 < 0) return;
    String rest = s.substring(p2 + 1);
    rest.trim();
    if (rest.startsWith(",")) rest = rest.substring(1);
    int c1 = rest.indexOf(',');
    int c2 = (c1 >= 0) ? rest.indexOf(',', c1 + 1) : -1;
    if (c1 < 0 || c2 < 0) return;
    int len = rest.substring(c1 + 1, c2).toInt();
    String payload = rest.substring(c2 + 1);
    payload.trim();
    if (payload.startsWith("\"")) payload = payload.substring(1);
    if (payload.endsWith("\""))  payload = payload.substring(0, payload.length() - 1);
    if (len > 0 && payload.length() > len) payload = payload.substring(0, len);
    if (payload.length() == 0) return;
    Serial.printf("[CELL↓] MQTT命令: %s\n", payload.c_str());
    navigation_enqueue_command(payload.c_str());
}

// ---- 转义 JSON 引号/反斜杠，塞进 AT+MPUB 字符串参数 ----
static int cell_escape(const char* src, char* dst, int dstSize)
{
    int j = 0;
    for (int i = 0; src[i] && j < dstSize - 3; i++) {
        char ch = src[i];
        if      (ch == '\\') { dst[j++] = '\\'; dst[j++] = '\\'; }
        else if (ch == '"')  { dst[j++] = '\\'; dst[j++] = '"';  }
        else if (ch == '\n' || ch == '\r') { /* 丢弃换行 */ }
        else                  { dst[j++] = ch; }
    }
    dst[j] = 0;
    return j;
}

// ===================== 非阻塞指令发送 / 轮询 =====================
static void cell_tx(const char* cmd, unsigned long timeout, const char* okExtra)
{
    sCell.println(cmd);
    Serial.printf("[CELL→] %s\n", cmd);
    g_awaitStart   = millis();
    g_awaitTimeout = timeout;
    g_awaitOkExtra = okExtra;
    g_txPending    = true;
    g_txResult     = 0;
}

// 返回 1=成功  -1=失败/超时  0=仍在等待（本帧立即返回，绝不阻塞）
static int cell_poll_tx(void)
{
    if (g_txResult != 0) {
        int r = g_txResult;
        g_txResult = 0;
        return r;
    }
    if (millis() - g_awaitStart > g_awaitTimeout) {
        g_txPending = false;
        return -1;            // 超时
    }
    return 0;                 // 还在等，本帧返回
}

// 建连步骤推进（上一条指令成功时调用）
static void advance_state(void)
{
    switch (g_state) {
        case CELL_OFF:     g_state = CELL_GPRS;    break;
        case CELL_GPRS:    g_state = CELL_NETOPEN; break;
        case CELL_NETOPEN: g_state = CELL_CFG;     break;
        case CELL_CFG:     g_state = CELL_CONNECT; break;
        case CELL_CONNECT: g_state = CELL_MCONNECT; break;
        case CELL_MCONNECT:
            g_state      = CELL_READY;
            g_subPending = true;                   // 进入 READY 后订阅 command
            Serial.println("[CELL] 4G MQTT 已连接");
            break;
        default: break;
    }
}

// ===================== 对外接口 =====================
void cellular_init(void)
{
    sCell.begin(CELL_UART_BAUD, SERIAL_8N1, CELL_RX_PIN, CELL_TX_PIN);
    Serial.printf("[CELL] 4G/GPS 串口初始化 RX=%d TX=%d @%d（开机自动上电，无手动开关）\n",
                  CELL_RX_PIN, CELL_TX_PIN, CELL_UART_BAUD);
#if CELL_PWR_PIN >= 0
    pinMode(CELL_PWR_PIN, OUTPUT);
    digitalWrite(CELL_PWR_PIN, HIGH);    // 空闲高电平（不按下）
#endif
    // 开机自动上电：先探测模块是否已在运行，无回音再按 PWRKEY。
    g_powered     = false;
    g_powerPhase  = PWR_PROBE;
    g_powerTick   = millis();
    g_probeSent   = 0;
    g_rxAnyByte   = false;
    g_state       = CELL_OFF;
    g_txPending   = false;
    g_txResult    = 0;
    g_subPending  = false;
    Serial.println("[CELL] 开机自动上电流程启动（先探测模块是否已在线）");
}

bool cellular_module_powered(void) { return g_powered; }

bool cellular_publish(const char* topic, const char* payload)
{
    if (g_state != CELL_READY) return false;
    static char esc[640];
    cell_escape(payload, esc, sizeof(esc));
    char cmd[768];
    int n = snprintf(cmd, sizeof(cmd), "AT+MPUB=\"%s\",0,0,\"%s\"", topic, esc);
    if (n >= (int)sizeof(cmd)) {
        Serial.println("[CELL] MPUB 指令过长，丢弃");
        return false;
    }
    // fire-and-forget：QoS0 本就不可靠，发出即可，不阻塞等 OK（避免卡 UI）
    sCell.println(cmd);
    Serial.printf("[CELL→] 发布 %s (%d字节)\n", topic, (int)strlen(payload));
    return true;
}

void cellular_subscribe(const char* topic)
{
    strncpy(g_subTopic, topic, sizeof(g_subTopic) - 1);
    g_subTopic[sizeof(g_subTopic) - 1] = 0;
    g_subPending = true;
}

bool cellular_ready(void) { return g_state == CELL_READY; }

// ===================== 主循环（每帧，非阻塞） =====================
void cellular_loop(void)
{
    // 模块开机即常驻（无手动开关），每帧都要跑：探测/上电时序 + 建连 + 读下行。
    handle_power();          // 非阻塞在线探测 / PWRKEY 时序
    cell_uart_pump();        // 非阻塞读取：下行命令 + AT 响应

    // 探测/上电序列未完成前，不推进建连状态机
    if (g_powerPhase != PWR_IDLE) return;

    unsigned long now = millis();

    // ===================== READY：仅维持订阅 =====================
    if (g_state == CELL_READY) {
        if (g_subPending) {
            if (!g_txPending) {
                char cmd[96];
                snprintf(cmd, sizeof(cmd), "AT+MSUB=\"%s\",0", g_subTopic);
                cell_tx(cmd, 2000, NULL);
            } else if (cell_poll_tx() == 1) {
                g_subPending = false;
                Serial.printf("[CELL] 已订阅 %s\n", g_subTopic);
            }
        }
        return;   // ready 后不再推建连状态机
    }

    // ===================== 正在等待上一条指令响应：轮询，绝不阻塞 =====================
    if (g_txPending) {
        int r = cell_poll_tx();
        if (r == 1)      advance_state();
        else if (r == -1) {
            Serial.println("[CELL] 指令超时/失败，退回重发");
            g_state     = CELL_OFF;   // 从头重试（模块可能尚未就绪或 APN 异常）
            g_subPending = false;
        }
        return;
    }

    // ===================== 为当前状态发出下一条指令（带节流） =====================
    long dt = (long)(now - g_stepTick);
    if (dt < (long)STEP_GAP) return;
    g_stepTick = now;

    switch (g_state) {
        case CELL_OFF:
            // 模块开机后需几秒才应答 AT；超时会退回本状态重发，非阻塞
            cell_tx("AT", 3000, NULL);
            break;
        case CELL_GPRS:
            cell_tx("AT+QICSGP=1,1,\"\",\"\",\"\"", 1500, NULL);   // APN 自动
            break;
        case CELL_NETOPEN:
            cell_tx("AT+NETOPEN", 8000, NULL);
            break;
        case CELL_CFG: {
            char cfg[96];
            snprintf(cfg, sizeof(cfg), "AT+MCONFIG=\"esp32_%s\",\"%s\",\"%s\"",
                     RESCUE_DEVICE_ID, RESCUE_MQTT_USER, RESCUE_MQTT_PASS);
            cell_tx(cfg, 1500, NULL);
            break;
        }
        case CELL_CONNECT: {
            char ip[96];
            snprintf(ip, sizeof(ip), "AT+MIPSTART=\"%s\",%d", RESCUE_MQTT_HOST, RESCUE_MQTT_PORT);
            cell_tx(ip, 8000, "CONNECT OK");
            break;
        }
        case CELL_MCONNECT:
            cell_tx("AT+MCONNECT=1,60", 5000, NULL);
            break;
        default:
            break;
    }
}
