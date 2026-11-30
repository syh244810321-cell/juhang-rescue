#include "gps.h"
#include "Arduino.h"
#include "ui.h"            // ui_Label59(经度) / ui_Label60(纬度)：SquareLine 生成，extern
#include "wifi_ntp.h"     // get_epoch_time()：北京时间（NTP 同步）
#include "cellular.h"     // cellular_module_powered()：等 4G/GPS 共用模块通电后再配置 GPS
#include <TinyGPSPlus.h>
#include <time.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>

// 跨核 TLS 串行锁（定义见 ai_chat.cpp）：逆地理编码的 HTTPS 与语音上传共用，避免 SSL 握手并发挤爆堆。
extern SemaphoreHandle_t g_netMutex;

// ============================================================================
//  GPS 模块（DX-CT511N 4G+GPS 二合一，经 UART1 / 引脚 41,42 通信）
//  实现方式：进 AT 模式 → 拉有源天线馈电 → 开 GNSS → 热启动 → 打开 NMEA 推流，
//            主循环把串口 NMEA 喂给 TinyGPSPlus 解析，刷新全局经纬度。
//  注意：示例里常见的 AT+MGPSANT=1 在 CT511N 上不存在（那是 DX-CT511B 的指令），
//        会导致天线不供电、0 卫星；CT511N 正确做法是 AT+CGDRT/SETV/GETV 三条。
// ============================================================================

// ===== 全局对象与状态 =====
HardwareSerial SerialGPS(GPS_UART_NUM);
TinyGPSPlus   gps;          // NMEA 解析器

bool   g_gps_ready = false;   // AT 模式进入 + GPS 配置是否成功
bool   g_gps_fix   = false;   // 当前是否有有效定位
double g_gps_lat   = 0;       // 纬度
double g_gps_lng   = 0;       // 经度
int    g_gps_sats  = 0;       // 参与定位卫星数
float  g_gps_speed = 0;       // 速度 km/h
char   g_gps_addr[160] = {0}; // 逆地理编码文字地址（高德）

double g_gps_alt    = 0;      // 海拔（米）
float  g_gps_course = 0;      // 航向（度）
bool   g_gps_time_valid = false;
int    g_gps_year = 0, g_gps_month = 0, g_gps_day = 0;
int    g_gps_hour = 0, g_gps_min = 0, g_gps_sec = 0;

// ===== 首定耗时诊断（串口可见，零运行时开销）=====
uint32_t g_gps_init_ms      = 0;   // gps_init 启动时刻（用于统计首定耗时）
bool     g_gps_fix_reported = false;
uint32_t g_gps_last_satlog  = 0;

// ===== AT 指令通用发送函数 =====
// 发送 AT 指令，限时等待响应，检测是否返回 OK 代表执行成功
static bool sendAT(const char* cmd, String* rsp = nullptr, uint32_t timeout = 1500)
{
    SerialGPS.println(cmd);
    if (rsp) rsp->clear();
    uint32_t t0 = millis();
    while (millis() - t0 < timeout)
    {
        while (SerialGPS.available())
        {
            char c = SerialGPS.read();
            if (rsp) *rsp += c;
        }
        delay(1);   // 让出 CPU：避免 gps_init 在 core0 长时间忙等饿死 idle 任务 → 触发看门狗复位
    }
    return (rsp && rsp->indexOf("OK") != -1);
}

// ===== 切换 AT 命令模式（核心）=====
static bool enterAtMode()
{
    while (SerialGPS.available()) SerialGPS.read();   // 清空旧数据流
    SerialGPS.print("+++");   // ⭐关键：print 不带 \r\n！不能用 println
    delay(1500);              // 静默等待，模块识别切换序列
    String res;
    sendAT("AT", &res, 1000);
    return res.indexOf("OK") != -1;
}

// ===== GPS 参数配置（CT511N 正确指令）=====
static void gpsConfig()
{
    // 1) 有源天线馈电：必须在 AT+MGPSC=1 之前，否则天线不通 → 0 卫星
    sendAT("AT+CGDRT=12,1");  delay(300);
    sendAT("AT+CGSETV=12,1"); delay(300);
    sendAT("AT+CGGETV=12");   delay(300);
    // 2) 开启 GNSS/GPS 定位引擎
    sendAT("AT+MGPSC=1");     delay(400);
    // 3) 启动模式：用热启动(1) 而非冷启动(3)。
    //    冷启动会清空历史星历、重新搜全部卫星，首次要 30s~2min；
    //    热启动复用模块备份的星历/位置，只要近期定位过、备份电池在，几秒就能重新锁定。
    //    仅在模块彻底掉电很久（星历过期）或搬到很远的地方时，才需改回 AT+GPSMODE=3 强制冷启动。
    sendAT("AT+GPSMODE=1");   delay(400);
    // 4) 输出全部类型 NMEA 语句（RMC/GGA/ZDA 等）
    sendAT("AT+MGPSGET=ALL,1"); delay(400);
}

// ===== 等模块真正"起来"（能回 AT）=====
// ★★ 2026-10-20 关键修复 ★★
//   cellular 的 PWRKEY 上电流程是：探测 4 次(约2s) → 拉低 PWRKEY 1s → 立刻置 g_powered=true(约 t=3s)。
//   但 DX-CT511N 被 PWRKEY 唤醒后要 10~20s 才把 AT 服务拉起来。
//   而 gps_start() 在 setup 里排在 cellular_init() 之前，gps_init 一看到 g_powered 就马上发 "+++"
//   ⇒ 必然打在一个还在开机中的模块上 ⇒ enterAtMode() 失败 ⇒ **AT+MGPSC=1 从未发出 ⇒ GNSS 引擎从未开启**
//   ⇒ 之后一颗星都收不到，直到重启（且重启又是同样的竞态）。
//   这就是"放室外放多久都没有定位"的头号原因。这里改成：先轮询 AT 直到模块应答，再进 AT 模式。
static bool waitModuleAt(uint32_t timeout_ms)
{
    uint32_t t0 = millis();
    int tries = 0;
    while (millis() - t0 < timeout_ms) {
        String r;
        if (sendAT("AT", &r, 800) && r.indexOf("OK") != -1) {
            Serial.printf("[GPS] 模块已应答 AT（等待 %lums，第 %d 次）\n",
                          (unsigned long)(millis() - t0), tries + 1);
            return true;
        }
        tries++;
        delay(700);
    }
    return false;
}

void gps_init(void)
{
    g_gps_init_ms = millis();   // 记录启动时刻，供首定耗时统计
    SerialGPS.begin(GPS_BAUD_RATE, SERIAL_8N1, PIN_GPS_RX, PIN_GPS_TX);

    // ---- 等 4G/GPS 模块确认通电 ----
    // GPS 与 4G 是同一颗 DX-CT511N、共用一路供电，供电由 cellular 模块负责（开机自动上电）。
    // 若在此不等就发 AT，命令会打到尚未上电的模块上，enterAtMode() 必然失败 → GPS 配不上。
    // 这里最多等 20s；超时也继续往下走（模块可能已在上电、只是回音慢），不阻塞死等。
    {
        uint32_t tw = millis();
        while (!cellular_module_powered() && (millis() - tw) < 20000) delay(100);
        Serial.printf("[GPS] 供电确认：%s（等待 %lums）\n",
                      cellular_module_powered() ? "已通电" : "未确认，仍尝试配置",
                      (unsigned long)(millis() - tw));
    }

    // ---- 关键优化：GPS 模块若全程未断电，复位 ESP32 后它仍在推送 NMEA、且内部保留热启动星历。
    //      此时若再跑 enterAtMode()+gpsConfig()，其中的 AT+MGPSC=1 会重新初始化 GNSS 引擎、
    //      把缓存的星历冲掉，导致“每次复位都重新搜星 1 分钟”。
    //      因此先探测：在 2.5s 窗口内能收到**真正的 NMEA 语句**，即认为已在推流，直接复用。
    //      ★ 2026-10-20：旧判据是"读到过任意一个 '$' 字节"——RX 悬空时 115200 下 2 秒能读进
    //        两万多个噪声字节，命中 0x24('$') 几乎必然 ⇒ 误判"已在推流" ⇒ 跳过 AT 配置
    //        ⇒ GNSS 引擎永不开启。现改为要求出现 ≥2 条 "$G"(*GGA/*RMC/*GSV 等) 才算真在推流。
    {
        char probe[256]; int pn = 0; int nmea = 0;
        uint32_t t0 = millis();
        while (millis() - t0 < 2500) {
            while (SerialGPS.available() && pn < (int)sizeof(probe) - 1)
                probe[pn++] = (char)SerialGPS.read();
            delay(5);
        }
        probe[pn] = 0;
        for (int i = 0; i + 1 < pn; i++)
            if (probe[i] == '$' && probe[i + 1] == 'G') nmea++;
        bool streaming = (nmea >= 2);
        Serial.printf("[GPS] 推流探测：%d 字节，NMEA 语句 %d 条 → %s\n",
                      pn, nmea, streaming ? "已在推流" : "未推流");
        // 丢弃已读到的零散字节，避免半句 NMEA 喂给解析器
        while (SerialGPS.available()) SerialGPS.read();
        if (streaming) {
            g_gps_ready = true;
            Serial.println("[GPS] 检测到模块已在推送NMEA，跳过AT重配置（保留热启动星历）");
            return;
        }
    }

    // 否则：首次上电 / 模块未配置，走完整 AT 初始化
    // ★ 先等模块真正能应答 AT（PWRKEY 后 10~20s），否则 "+++" 打在开机中的模块上必然失败。
    if (!waitModuleAt(20000)) {
        Serial.println("[GPS] 20s 内模块无 AT 应答（没上电/串口不通），交给主循环自愈重试");
        return;   // 不设 g_gps_ready：让 gps_update 的看门狗按退避补跑配置
    }
    delay(300);
    if (enterAtMode()) {
        Serial.println("[GPS] 进入 AT 模式，配置 GPS");
        gpsConfig();
        g_gps_ready = true;
    } else {
        Serial.println("[GPS] 无法进入 AT 模式，仍尝试直接接收 NMEA（主循环会自愈重试）");
        // 即便没进 AT 模式，若模块处于 NMEA 直出模式，下面仍会解析
    }
    delay(1000);
    Serial.println("[GPS] 就绪，等待定位");
}

// ===== 后台任务：异步初始化 GPS（避免 setup 阻塞导致开机黑屏）=====
// gps_init() 内有多段累计约 5 秒的阻塞 delay（等模块进 AT 模式 + 配置），
// 若放在 setup() 里会拖住主循环、导致屏幕要等 6~7 秒才点亮。
// 改成在 core 0 后台任务里跑，setup 立即返回、屏幕秒亮，GPS 在后台慢慢就绪。
static void gps_init_task(void* arg)
{
    (void)arg;
    gps_init();
    vTaskDelete(NULL);   // 一次性初始化，跑完自毁
}

void gps_start(void)
{
    xTaskCreatePinnedToCore(gps_init_task, "gps_init", 4096, NULL, 2, NULL, 0);
}

// ===== GPS 自愈（★ 2026-10-20 新增）=====
// 背景：冷启动时 gps_init 与 4G 上电存在竞态，AT 配置一旦没打成，GNSS 引擎就再也没被打开，
//       而旧代码只有"开机配一次"这一条路 ⇒ 整台设备直到重启都拿不到定位（用户侧：放室外一小时也没点）。
// 策略：模块已通电 + 一直没有 fix 时，按退避重跑一次完整配置；一旦定位成功就复位计数，
//       下次真掉线还能再救。重配放在 core0 独立任务里跑，绝不在主循环里阻塞 LVGL/音频。
static volatile bool g_reinitBusy   = false;
static uint8_t       g_reinitTries  = 0;
static uint32_t      g_nextReinitMs = 0;

static void gps_reinit_task(void* arg)
{
    (void)arg;
    Serial.printf("[GPS] 自愈重配开始（第 %u 次）\n", (unsigned)g_reinitTries);
    if (!waitModuleAt(15000)) {
        Serial.println("[GPS] 自愈失败：模块 15s 内不响应 AT（供电/接线问题，软件救不了）");
    } else if (enterAtMode()) {
        gpsConfig();
        g_gps_ready = true;
        Serial.println("[GPS] 自愈重配完成，GNSS 引擎已重新开启");
    } else {
        Serial.println("[GPS] 自愈失败：进不了 AT 模式（模块可能正在推流，+++ 未被识别）");
    }
    g_reinitBusy = false;
    vTaskDelete(NULL);
}

// ===== 主循环调用：数据接收与解析 =====
void gps_update(void)
{
    if (!g_gps_ready && !SerialGPS) return;   // 串口都没开就跳过
    static bool feedNMEA = false;
    static uint32_t lastByteMs = 0;
    while (SerialGPS.available())
    {
        char c = SerialGPS.read();
        lastByteMs = millis();                // 记录"串口上确实有字节"（用于区分哑口/在收噪声）
        if (c == '$') feedNMEA = true;        // NMEA 报文起始标志 $
        if (feedNMEA) gps.encode(c);          // 仅合法报文送入解析器
        if (c == '\n') feedNMEA = false;      // 换行代表一条报文结束
    }
    // 刷新全局
    if (gps.location.isValid()) {
        g_gps_fix   = true;
        g_gps_lat   = gps.location.lat();
        g_gps_lng   = gps.location.lng();
        g_gps_sats  = gps.satellites.value();
        g_gps_speed = gps.speed.kmph();
        g_gps_alt   = gps.altitude.meters();
        g_gps_course= gps.course.deg();
        // 拿到定位就复位自愈计数：真正掉线（车库里丢星再出来）时还能再救一次
        if (g_reinitTries) { g_reinitTries = 0; g_nextReinitMs = 0; }
        // 首次定位成功：打印耗时与卫星数（用于判断是热启动还是冷启动）
        if (!g_gps_fix_reported) {
            g_gps_fix_reported = true;
            uint32_t secs = (millis() - g_gps_init_ms) / 1000;
            Serial.printf("[GPS] 首次定位成功！耗时 %lu 秒, 参与定位卫星 %d 颗, 纬度 %.5f 经度 %.5f\n",
                          secs, g_gps_sats, g_gps_lat, g_gps_lng);
        }
    } else {
        // 未定位时每 5 秒打印一次搜星进度，便于现场判断（热启动应很快、冷启动会卡在低位）
        uint32_t now = millis();
        if (now - g_gps_last_satlog > 5000) {
            g_gps_last_satlog = now;
            int sats = gps.satellites.isValid() ? gps.satellites.value() : 0;
            Serial.printf("[GPS] 搜星中... 可见卫星 %d 颗（自启动已 %lu 秒，串口%s）\n",
                          sats, (now - g_gps_init_ms) / 1000,
                          (lastByteMs && (now - lastByteMs) < 3000) ? "有数据" : "无数据");
        }
        // ---- 自愈触发：模块已通电 + 未在重配 + 到达重试时刻 ----
        // 退避表：首次 90s（正常冷启动 TTFF 1~3 分钟，别太早打断搜星），之后 3/6/10/15 分钟，封顶 15 分钟。
        // 次数上限 8 次：真·天线没插/没上电时，无限重配只会每轮卡住自己的 AT 串口。
        if (cellular_module_powered() && !g_reinitBusy && g_reinitTries < 8) {
            if (g_nextReinitMs == 0) {
                g_nextReinitMs = now + 90000UL;
            } else if ((int32_t)(now - g_nextReinitMs) >= 0) {
                static const uint32_t kBackoff[] = {180000UL, 360000UL, 600000UL, 900000UL, 900000UL, 900000UL, 900000UL, 900000UL};
                g_reinitTries++;
                g_nextReinitMs = now + kBackoff[g_reinitTries - 1];
                g_reinitBusy = true;
                Serial.printf("[GPS] 自愈触发：%lu 秒无定位，重配 GNSS（第 %u 次）\n",
                              (unsigned long)((now - g_gps_init_ms) / 1000), (unsigned)g_reinitTries);
                if (xTaskCreatePinnedToCore(gps_reinit_task, "gps_reinit", 4096, NULL, 2, NULL, 0) != pdPASS) {
                    g_reinitBusy = false;
                    Serial.println("[GPS] 自愈任务创建失败（内存不足）");
                }
            }
        }
    }
}

bool gps_has_fix(void) { return g_gps_fix; }

// ===== 把经纬度刷到 screen5（用户已删除经纬度标签 label59/label60，此处保留接口、不再写标签） =====
void screen5_update_gps(void)
{
    // SquareLine 重导 Screen5 时已删除 ui_Label59(经度)/ui_Label60(纬度)，经纬度不再显示。
}

// ===== 生成可播报/显示的定位串 =====
void gps_location_str(char* buf, size_t n)
{
    if (!g_gps_fix) {
        snprintf(buf, n, "尚未定位，请把设备移到室外空旷处");
        return;
    }
    if (g_gps_addr[0])
        snprintf(buf, n, "纬度%.5f, 经度%.5f, %s", g_gps_lat, g_gps_lng, g_gps_addr);
    else
        snprintf(buf, n, "纬度%.5f, 经度%.5f, 海拔%.0f米, 卫星%d颗",
                 g_gps_lat, g_gps_lng, g_gps_alt, g_gps_sats);
}

// ===== 北京时间字符串（UTC+8，取自 NTP 系统时钟）=====
void gps_beijing_time(char* buf, size_t n)
{
    time_t t = (time_t)get_epoch_time();
    if (t <= 1700000000UL) { snprintf(buf, n, "--:--:--"); return; }
    struct tm* tmv = localtime(&t);
    if (!tmv) { snprintf(buf, n, "--:--:--"); return; }
    snprintf(buf, n, "%02d:%02d:%02d", tmv->tm_hour, tmv->tm_min, tmv->tm_sec);
}

// ===== WGS-84 → GCJ-02（火星坐标）转换 =====
// 高德/腾讯/百度等国内地图用的是 GCJ-02，而 GPS 模块输出的是 WGS-84。
// 不转换直接送高德，地址会偏移几百米。标准算法如下（仅中国境内偏移，境外原样返回）。
static const double GCJ_PI    = 3.14159265358979323846;
static const double GCJ_A     = 6378245.0;
static const double GCJ_EE    = 0.00669342162296594323;

static bool gcj_out_of_china(double lat, double lon)
{
    return !(lon > 73.66 && lon < 135.05 && lat > 3.86 && lat < 53.55);
}
static double gcj_tlat(double x, double y)
{
    double r = -100.0 + 2.0*x + 3.0*y + 0.2*y*y + 0.1*x*y + 0.2*sqrt(fabs(x));
    r += (20.0*sin(6.0*x*GCJ_PI) + 20.0*sin(2.0*x*GCJ_PI)) * 2.0/3.0;
    r += (20.0*sin(y*GCJ_PI) + 40.0*sin(y/3.0*GCJ_PI)) * 2.0/3.0;
    r += (160.0*sin(y/12.0*GCJ_PI) + 320.0*sin(y*GCJ_PI/30.0)) * 2.0/3.0;
    return r;
}
static double gcj_tlon(double x, double y)
{
    double r = 300.0 + x + 2.0*y + 0.1*x*x + 0.1*x*y + 0.1*sqrt(fabs(x));
    r += (20.0*sin(6.0*x*GCJ_PI) + 20.0*sin(2.0*x*GCJ_PI)) * 2.0/3.0;
    r += (20.0*sin(x*GCJ_PI) + 40.0*sin(x/3.0*GCJ_PI)) * 2.0/3.0;
    r += (150.0*sin(x/12.0*GCJ_PI) + 300.0*sin(x/30.0*GCJ_PI)) * 2.0/3.0;
    return r;
}
void wgs84_to_gcj02(double wlat, double wlon, double* glat, double* glon)
{
    if (gcj_out_of_china(wlat, wlon)) { *glat = wlat; *glon = wlon; return; }
    double dlat = gcj_tlat(wlon - 105.0, wlat - 35.0);
    double dlon = gcj_tlon(wlon - 105.0, wlat - 35.0);
    double radlat = wlat / 180.0 * GCJ_PI;
    double magic = sin(radlat);
    magic = 1.0 - GCJ_EE * magic * magic;
    double sqrtmagic = sqrt(magic);
    dlat = (dlat * 180.0) / ((GCJ_A * (1.0 - GCJ_EE)) / (magic * sqrtmagic) * GCJ_PI);
    dlon = (dlon * 180.0) / (GCJ_A / sqrtmagic * cos(radlat) * GCJ_PI);
    *glat = wlat + dlat;
    *glon = wlon + dlon;
}

// ===== 逆地理编码：经纬度 → 高德文字地址 =====
// 由 net_task 周期调用（自带节流），结果存入 g_gps_addr，供语音“我在哪”/日后界面显示使用。
bool gps_reverse_geocode(void)
{
    if (!g_gps_fix) return false;
    if (WiFi.status() != WL_CONNECTED) return false;

    // 节流：纯时间节流，距上次查询 <30s 直接跳过（避免刷爆高德配额）。
    // 注意：原先的"移动<100m"判定会被 GPS 浮点抖动击穿——户外 GPS 每秒漂移常 >0.001°(≈111m)，
    // 导致移动阈值永远不满足、每个网络周期都发 HTTPS，既烧配额又让 TLS 缓冲反复分配/释放、
    // 堆被切碎，最终天气/导航握手时拿不到连续 50KB → -32512 SSL Memory allocation failed。
    static uint32_t s_lastTick = 0;
    uint32_t now = millis();
    if (s_lastTick != 0 && (now - s_lastTick < 30000)) return false;

    // WGS-84 → GCJ-02（高德坐标系），注意高德 location 格式是 “经度,纬度”
    double clat, clon;
    wgs84_to_gcj02(g_gps_lat, g_gps_lng, &clat, &clon);
    char loc[48];
    snprintf(loc, sizeof(loc), "%.6f,%.6f", clon, clat);

    String url = String("https://restapi.amap.com/v3/geocode/regeo?location=")
               + String(loc) + "&key=" + String(AMAP_KEY) + "&extensions=base&output=JSON";

    bool ok = false;
    if (g_netMutex) xSemaphoreTake(g_netMutex, pdMS_TO_TICKS(8000));
    {
        WiFiClientSecure client;
        client.setInsecure();          // 原型跳过证书校验
        HTTPClient https;
        https.setConnectTimeout(5000);
        https.setTimeout(6000);
        if (https.begin(client, url)) {
            int code = https.GET();
            if (code == HTTP_CODE_OK) {
                String p = https.getString();
                https.end();
                int js = p.indexOf('{');
                if (js >= 0) {
                    JsonDocument doc;   // ArduinoJson7 写法
                    if (!deserializeJson(doc, p.substring(js)) && doc["status"] == "1") {
                        const char* addr = doc["regeocode"]["formatted_address"] | "";
                        strlcpy(g_gps_addr, addr, sizeof(g_gps_addr));
                        ok = true;
                        Serial.printf("[GPS] 逆地理编码：%s\n", g_gps_addr);
                    } else {
                        Serial.printf("[GPS] 逆地理编码失败 status=%s info=%s\n",
                                       doc["status"] | "?", doc["info"] | "?");
                    }
                }
            } else {
                https.end();
                Serial.printf("[GPS] 逆地理编码 HTTP %d\n", code);
            }
        } else {
            Serial.println("[GPS] 逆地理编码 无法建立连接");
        }
    }
    if (g_netMutex) xSemaphoreGive(g_netMutex);

    // 无论成败都更新节流基线，避免失败时空转狂刷
    s_lastTick = now;
    return ok;
}
