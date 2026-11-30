#include "navigation.h"
#include "gps.h"            // g_gps_fix / g_gps_lat / g_gps_lng / wgs84_to_gcj02 / AMAP_KEY
#include "things_cloud.h"  // RESCUE_API_BASE / RESCUE_DEVICE_ID
#include "VoiceRecognizer.h" // tts_speak：导航拐点语音播报（异步播放，loop 内可安全调用）
#include "AudioManager.h"   // set_voice：远程语音指导音频 URL 播报
#include "ws2812.h"        // led_off / led_set_r：处理 WARNING_LIGHT_ON/OFF 命令（救援衣警示灯）
#include "ui.h"            // ui_Label72（「预估时长」ui_Label71 已于 2026-10-17 删除）
#include <WiFi.h>
#include "mem_diag.h"       // 2026-10-15c：任务栈水位取证登记（纯诊断）
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <math.h>
#include <string.h>
#include "psram_alloc.h"    // 大缓冲统一分配（优先 PSRAM）
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

// 与 gps.cpp / ai_chat.cpp 共用：串行化跨核 TLS，避免 SSL 内存竞争
extern SemaphoreHandle_t g_netMutex;

// ===================== 状态 =====================
// ★★★ 跨核铁律（勿破）★★★
// 本文件的导航后台任务 navigation_task 跑在 core0，主循环 loop() 跑在 core1。
// LVGL **不是线程安全**的：若 core0 的 adopt_target()/navigation_cancel() 直接调
// lv_label_set_text(ui_Label72)，会与 core1 的 navigation_refresh_ui() 同时改同一个
// label 的文本缓冲 → 同一块被 free 两次 → ESP-IDF 报
//   CORRUPT HEAP: Bad head at 0x3d80xxxx. Expected 0xabba1234 got 0x3d80xxxx
//   assert failed: multi_heap_free
// 然后 PANIC 重启（表现为"网页一下发导航目标，设备立刻重启循环"）。
// 因此：**core0 只改这些 volatile 状态变量，绝不调用任何 lv_/ui_ 开头的函数**；
// ui_Label72 的读写在 core1 的 navigation_refresh_ui() 里统一完成。
volatile bool g_navActive = false;
static char   g_destName[64] = {0};   // 目的地名称（可选）
static char   g_destAddr[160] = {0};  // 目的地址（网站下发文字，写 label68）
static double g_destLat = 0, g_destLng = 0;   // 目的地 GCJ-02（高德坐标系）
static long long g_navIssuedAt = 0;            // 已采纳目标的变更标识（毫秒时间戳，需 64 位）
static volatile bool g_pending = false;       // 已收到目标但还没规划（等 GPS 或重试）
static volatile bool g_navUiReset = false;    // core0 请求 core1 复位并隐藏预估标签（取消导航时置位）
// ★2026-10-17：规划失败必须可见——原先 https_get_json 静默返回 false，
// 预估路程永远停在"规划中..."，看不出是 key/网络/内存哪一环出问题。
static volatile bool g_planErr = false;       // 连续规划失败：UI 显示"规划失败·重试中"
static int      g_planFails   = 0;            // 连续失败次数（成功即清零）
static uint32_t g_planRetryAt = 0;            // 下次允许重试的 millis 时刻（退避，避免每 3 秒打高德）

// 路线：全程距离/总时间 + 分步（action + 起点 + 该步距离）
#define NAV_MAX_STEPS 32
typedef struct {
    uint8_t action;     // 0直行 1右拐 2左拐 3右掉头 4左掉头
    double  lat, lng;   // 该步起点 GCJ-02（用于判断当前所在路段）
    int     dist;       // 该步距离(米)
} nav_step_t;
static nav_step_t g_steps[NAV_MAX_STEPS];
static int  g_stepCount = 0;
static int  g_curStep   = 0;
static int  g_routeDistM = 0;   // 全程距离(米)
static int  g_routeDurS  = 0;   // 全程时间(秒)

// 导航语音播报状态（避免同一步重复播报 / 频繁打断）
static int      g_annStep   = -2;   // 已播报到的路段（=-2 表示待播“开始导航”）
static uint32_t g_annCD     = 0;    // 播报冷却结束时刻
static bool     g_annStarted = false;

// 矢量地图用的完整路线几何（GCJ-02）：拼接高德步行路线各 step 的 polyline
// ★ 2026-10-14k：改为 PSRAM 动态分配（6.4KB 内部 DRAM ⇒ PSRAM），在 navigation_start() 里分配。
nav_pt_t* g_routePts = NULL;
int      g_routePtCount = 0;
double   g_routeLatMin = 0, g_routeLatMax = 0, g_routeLngMin = 0, g_routeLngMax = 0;
bool     g_routeBBoxValid = false;

// 追加一个路线点到 g_routePts（同时维护包围盒），超过上限则丢弃
static void append_route_point(double lat, double lng)
{
    if (!g_routePts) return;                                  // ★PSRAM 分配失败则静默不收集
    if (g_routePtCount >= NAV_MAX_ROUTE_PTS) return;
    g_routePts[g_routePtCount].lat = lat;
    g_routePts[g_routePtCount].lng = lng;
    if (g_routePtCount == 0) {
        g_routeLatMin = g_routeLatMax = lat;
        g_routeLngMin = g_routeLngMax = lng;
    } else {
        if (lat < g_routeLatMin) g_routeLatMin = lat;
        if (lat > g_routeLatMax) g_routeLatMax = lat;
        if (lng < g_routeLngMin) g_routeLngMin = lng;
        if (lng > g_routeLngMax) g_routeLngMax = lng;
    }
    g_routePtCount++;
}

// 地图屏访问器：暴露目的地字段（navigation.cpp 内为 static）
double      nav_dest_lat(void) { return g_destLat; }
double      nav_dest_lng(void) { return g_destLng; }
const char* nav_dest_name(void) { return g_destName; }
const char* nav_dest_addr(void) { return g_destAddr; }

// ===================== 工具 =====================
static double haversine_m(double lat1, double lon1, double lat2, double lon2)
{
    const double R = 6371000.0;
    double dLat = (lat2 - lat1) * PI / 180.0;
    double dLon = (lon2 - lon1) * PI / 180.0;
    double a = sin(dLat/2)*sin(dLat/2) + cos(lat1*PI/180.0)*cos(lat2*PI/180.0)*sin(dLon/2)*sin(dLon/2);
    return 2.0 * R * asin(sqrt(a));
}

// 把高德 step.action 文本映射到图标编号（0直行 1右拐 2左拐 3右掉头 4左掉头）
static uint8_t action_code(const char* act)
{
    if (!act) return 0;
    if (strstr(act, "掉头")) return strstr(act, "右") ? 3 : 4;  // 右掉头 / 左掉头
    if (strstr(act, "右"))   return 1;                         // 右转 / 右后方转弯 / 靠右
    if (strstr(act, "左"))   return 2;                         // 左转 / 左后方转弯 / 靠左
    return 0;                                                  // 直行 / 到达目的地 / 其他
}

// 转向动作 → 中文（用于语音播报）
static const char* action_cn(uint8_t a)
{
    switch (a) {
        case 1: return "右转";
        case 2: return "左转";
        case 3: return "右掉头";
        case 4: return "左掉头";
        default: return "直行";
    }
}

// 转向图标：原 ui_Image1/21/22/23/24 在 SquareLine 重新导出 Screen5 时已被删除，
// 改为安全降级——不再操作已不存在的 LVGL 对象，转向提示由 tts_speak 语音播报承担。
static void hide_all_turn_icons(void)
{
    // 转向图标已从 UI 移除，无对象可隐藏。
}

// 显示某个转向图标（其余隐藏）——当前 UI 无对应图标，降级为空操作，
// 转向意图仍通过 tts_speak 在 navigation_refresh_ui 里播报。
static void show_turn_icon(uint8_t code)
{
    (void)code;
    // 无对应 LVGL 图标，降级为空操作。
}

// 预估时间格式化（剩余秒 → "X分" / "X时Y分"）
static const char* fmt_duration(int sec)
{
    static char buf[24];
    if (sec <= 0) { snprintf(buf, sizeof(buf), "0分"); return buf; }
    int m = sec / 60;
    if (m >= 60) {
        int h = m / 60; m = m % 60;
        snprintf(buf, sizeof(buf), "%d时%d分", h, m);
    } else {
        snprintf(buf, sizeof(buf), "%d分", m + (sec % 60 >= 30 ? 1 : 0)); // 四舍五入
    }
    return buf;
}

// 预估路程格式化（米 → "X米" / "X.X公里"）
static const char* fmt_distance(int m)
{
    static char buf[24];
    if (m >= 1000) snprintf(buf, sizeof(buf), "%.1f公里", m / 1000.0);
    else           snprintf(buf, sizeof(buf), "%d米", m);
    return buf;
}

// 最小 URL 编码：保留 unreserved 字符，空格→%20，其余字节百分号编码（含中文 UTF-8 多字节）
static void url_encode(const char* src, String& out)
{
    static const char* hex = "0123456789ABCDEF";
    for (const char* p = src; *p; ++p) {
        unsigned char c = (unsigned char)*p;
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') {
            out += (char)c;
        } else if (c == ' ') {
            out += "%20";
        } else {
            out += '%';
            out += hex[(c >> 4) & 0xF];
            out += hex[c & 0xF];
        }
    }
}

// HTTPS GET 取 JSON 字符串（调用方需已持 g_netMutex）
static bool https_get_json(const char* url, String& out)
{
    WiFiClientSecure client;
    client.setInsecure();          // 原型跳过证书校验
    HTTPClient https;
    https.setConnectTimeout(8000);
    https.setTimeout(12000);
    if (!https.begin(client, url)) {           // ★2026-10-17：失败分支必须出声（原本静默）
        Serial.println("[NAV] HTTPS begin 失败（TLS 握手/内存不足）");
        return false;
    }
    int code = https.GET();
    if (code != HTTP_CODE_OK) {
        Serial.printf("[NAV] HTTPS GET 失败 code=%d\n", code);
        https.end();
        return false;
    }
    out = https.getString();
    https.end();
    if (out.indexOf('{') < 0) {
        Serial.printf("[NAV] 响应非 JSON（%u 字节）\n", (unsigned)out.length());
        return false;
    }
    return true;
}

// 地理编码：文字地址 → GCJ-02 坐标。成功返回 true 并写入 *glat/*glng
static bool geocode(const char* address, double* glat, double* glng)
{
    String enc;
    url_encode(address, enc);
    String url = String("https://restapi.amap.com/v3/geocode/geocode?address=")
               + enc + "&key=" + String(AMAP_KEY) + "&output=JSON";
    String p;
    if (!https_get_json(url.c_str(), p)) return false;
    JsonDocument doc;                       // ArduinoJson7 动态分配
    if (deserializeJson(doc, p)) return false;
    if (doc["status"] != "1") {             // ★2026-10-17：把高德的拒绝原因打出来（10005=IP与Key绑定不符）
        Serial.printf("[NAV] 高德地理编码被拒：%s (%s)\n",
                      doc["info"] | "?", doc["infocode"] | "?");
        return false;
    }
    const char* loc = doc["geocodes"][0]["location"] | "";   // "经度,纬度"
    if (!loc[0]) return false;
    double lon = 0, lat = 0;
    if (sscanf(loc, "%lf,%lf", &lon, &lat) != 2) return false;
    *glng = lon; *glat = lat;
    return true;
}

// 规划步行路线：origin/dest 均为 GCJ-02（高德坐标系）。成功解析 steps。
// 调用方需已持 g_netMutex。
static bool plan_walking_route(double oLat, double oLng, double dLat, double dLng)
{
    char orig[32], dest[32];
    snprintf(orig, sizeof(orig), "%.6f,%.6f", oLng, oLat);   // 高德格式：经度,纬度
    snprintf(dest, sizeof(dest), "%.6f,%.6f", dLng, dLat);
    String url = String("https://restapi.amap.com/v3/direction/walking?origin=")
               + String(orig) + "&destination=" + String(dest)
               + "&key=" + String(AMAP_KEY) + "&output=JSON";
    String p;
    if (!https_get_json(url.c_str(), p)) return false;
    JsonDocument doc;
    if (deserializeJson(doc, p)) return false;
    if (doc["status"] != "1") {             // ★2026-10-17：把高德的拒绝原因打出来（10005=IP与Key绑定不符）
        Serial.printf("[NAV] 高德步行规划被拒：%s (%s)\n",
                      doc["info"] | "?", doc["infocode"] | "?");
        return false;
    }
    JsonObject path = doc["route"]["paths"][0].as<JsonObject>();
    if (!path) return false;
    // 高德 distance/duration 是字符串（如 "10305"），用 atoi 显式转 int，避免任何解析歧义
    const char* distRaw = path["distance"] | "0";
    const char* durRaw  = path["duration"] | "0";
    g_routeDistM = atoi(distRaw);
    g_routeDurS  = atoi(durRaw);
    Serial.printf("[NAV] 高德原始 distance=\"%s\" duration=\"%s\" -> %d 米 / %d 秒\n",
                  distRaw, durRaw, g_routeDistM, g_routeDurS);
    g_stepCount = 0; g_curStep = 0;
    g_routePtCount = 0; g_routeBBoxValid = false;   // 重置矢量路线几何
    JsonArray steps = path["steps"].as<JsonArray>();

    // ---- 第一遍：统计整条步行路线原始点数 ----
    // 高德 polyline 非常密（几百米就可能上百点），长距离路线常达上千点；
    // 若直接全量塞进 g_routePts（上限 NAV_MAX_ROUTE_PTS=400）会被静默截断，
    // 导致矢量线只画了开头一段、到不了终点（辅助线断在途中）。
    int totalRaw = 0;
    for (JsonObject step : steps) {
        const char* poly = step["polyline"] | "";
        const char* q = poly;
        while (q && *q) {
            double lon = 0, lat = 0;
            if (sscanf(q, "%lf,%lf", &lon, &lat) == 2) totalRaw++;
            const char* semi = (const char*)strchr(q, ';');
            if (!semi) break;
            q = semi + 1;
        }
    }
    // 抽稀步长：保证保留“首点(起点)+末点(终点)”后，中间按步长等距采样，
    // 总点数 <= NAV_MAX_ROUTE_PTS，从而矢量线一定从起点连到终点，不再中途断裂。
    int stride = 1;
    if (totalRaw > NAV_MAX_ROUTE_PTS)
        stride = (totalRaw - 1 + NAV_MAX_ROUTE_PTS - 2) / (NAV_MAX_ROUTE_PTS - 1); // ceil((N-1)/(C-1))
    if (stride < 1) stride = 1;

    // ---- 第二遍：记录每步元数据 + 按步长抽稀写入路线点 ----
    int rawIdx = 0;
    for (JsonObject step : steps) {
        if (g_stepCount >= NAV_MAX_STEPS) break;
        nav_step_t* s = &g_steps[g_stepCount];
        s->dist   = step["distance"] | 0;
        s->action = action_code(step["action"] | "直行");
        // 解析整条 polyline（高德格式 "经度,纬度;经度,纬度;..."），按步长抽稀拼接成矢量路线
        const char* poly = step["polyline"] | "";
        const char* p = poly;
        double lon = 0, lat = 0;
        bool first = true;
        while (p && *p) {
            if (sscanf(p, "%lf,%lf", &lon, &lat) == 2) {
                bool isLast = (rawIdx == totalRaw - 1);
                // 强制保留首点(rawIdx==0)与末点(整条路线最后一点)，中间按 stride 等距抽稀
                if (rawIdx == 0 || isLast || (rawIdx % stride == 0)) {
                    append_route_point(lat, lon);       // 注意高德是 经度,纬度
                }
                if (first) { s->lng = lon; s->lat = lat; first = false; }
                rawIdx++;
            }
            const char* semi = (const char*)strchr(p, ';');
            if (!semi) break;
            p = semi + 1;
        }
        g_stepCount++;
    }
    g_routeBBoxValid = (g_routePtCount > 0);
    return g_stepCount > 0;
}

// 规划当前目标（需在 g_netMutex 已持有时调用）：
// 若后端已给坐标则用（已是 GCJ-02），否则对地址做地理编码，再步行规划。
static void plan_now(void)
{
    double oLat, oLng;
    wgs84_to_gcj02(g_gps_lat, g_gps_lng, &oLat, &oLng);   // 当前 GPS → GCJ-02
    double dLat = g_destLat, dLng = g_destLng;
    if (dLat == 0.0 && dLng == 0.0) {
        if (!geocode(g_destAddr, &dLat, &dLng)) {
            Serial.println("[NAV] 地理编码失败，无法规划路线");
            return;
        }
        g_destLat = dLat; g_destLng = dLng;
    }
    if (plan_walking_route(oLat, oLng, dLat, dLng)) {
        g_pending = false;
        g_planErr = false;
        g_planFails = 0;
        g_planRetryAt = 0;
        Serial.printf("[NAV] 规划起点(GCJ-02)=%.6f,%.6f  终点(GCJ-02)=%.6f,%.6f\n",
                      oLat, oLng, dLat, dLng);
        Serial.printf("[NAV] 路线规划完成：%d 步，全程 %d 米 / %.1f 分\n",
                      g_stepCount, g_routeDistM, g_routeDurS / 60.0);
        // 起终点几乎重合：说明下发的终点坐标≈设备当前位置，多为平台把设备自身坐标当成了目标
        if (g_routeDistM < 50) {
            Serial.printf("[NAV] ⚠ 规划距离仅 %d 米，起点与终点几乎重合！\n"
                          "      请检查网页下发的导航目标坐标：是否为设备自身当前 GPS 位置？\n",
                          g_routeDistM);
        }
    } else {
        // ★2026-10-17：失败退避重试（3s→6s→12s→30s→60s 封顶），并让屏幕显示"规划失败·重试中"，
        //   不再永远停在"规划中..."（真凶多为高德 key 的 IP 白名单不含设备出口 IP → info=INVALID_USER_IP/10005）。
        if (g_planFails < 99) g_planFails++;
        static const uint32_t backoff[] = {3000, 6000, 12000, 30000, 60000};
        int bi = (g_planFails - 1) < 5 ? (g_planFails - 1) : 4;
        g_planRetryAt = millis() + backoff[bi];
        if (g_planFails >= 2) g_planErr = true;
        Serial.printf("[NAV] 路线规划失败（第 %d 次），%u 秒后重试\n",
                      g_planFails, (unsigned)(backoff[bi] / 1000));
    }
}

// ===================== 目标采纳 / 取消 =====================
static void adopt_target(const char* name, const char* addr, double latGCJ, double lngGCJ, long long issuedAt)
{
    strlcpy(g_destName, name && name[0] ? name : (addr && addr[0] ? addr : "目的地"), sizeof(g_destName));
    strlcpy(g_destAddr, addr ? addr : "", sizeof(g_destAddr));
    g_destLat = latGCJ; g_destLng = lngGCJ;
    g_navIssuedAt = issuedAt;
    g_navActive = true;
    g_pending = true;                 // 等规划（有 GPS 后在任务里补规划）
    g_planErr = false;                // ★新目标：清空上次的失败状态与退避计时
    g_planFails = 0;
    g_planRetryAt = 0;
    g_stepCount = 0; g_curStep = 0;
    g_routeDistM = 0; g_routeDurS = 0;
    g_annStarted = false; g_annStep = -2; g_annCD = 0;   // 重置语音播报状态
    // ★ 不在这里碰 LVGL！本函数由 core0 的 navigation_task 调用；
    //   置位后由 core1 的 navigation_refresh_ui() 显示"规划中..."（g_pending 分支）。
    g_navUiReset = false;   // 目标已重新采纳，取消"待复位"标记（由 core1 消费）
    Serial.printf("[NAV] 收到目的地：%s\n", g_destAddr[0] ? g_destAddr : g_destName);
}

void navigation_cancel(void)
{
    g_navActive = false;
    g_pending = false;
    g_planErr = false;
    g_planFails = 0;
    g_planRetryAt = 0;
    g_destName[0] = 0; g_destAddr[0] = 0;
    g_destLat = 0; g_destLng = 0;
    g_navIssuedAt = 0;
    g_stepCount = 0; g_curStep = 0;
    g_routeDistM = 0; g_routeDurS = 0;
    g_routePtCount = 0; g_routeBBoxValid = false;   // 清空矢量路线
    g_annStarted = false; g_annStep = -2; g_annCD = 0;   // 重置语音播报状态
    hide_all_turn_icons();           // 所有转向图标恢复隐藏（当前为空操作）
    // ★ 不在这里碰 LVGL！本函数可能由 core0 的导航任务调用（轮询到 INACTIVE/取消）。
    //   只置"待复位"标志，ui_Label72 的隐藏与复位由 core1 的 navigation_refresh_ui() 完成。
    g_navUiReset = true;
    Serial.println("[NAV] 导航已取消");
}

// MQTT 指令（跨核安全）：core1 的 MQTT 回调只负责把 JSON 入队，
// 真正解析+采纳由下面的导航后台任务（core0）消费，避免跨核直接改导航状态。
static char          g_cmdBuf[384];
static volatile bool g_cmdPending = false;
void navigation_enqueue_command(const char* json)
{
    if (!json) return;
    int n = (int)strlen(json);
    if (n >= (int)sizeof(g_cmdBuf)) n = (int)sizeof(g_cmdBuf) - 1;
    memcpy(g_cmdBuf, json, n);
    g_cmdBuf[n] = 0;
    g_cmdPending = true;
}

// 统一处理 PLAY_AUDIO 命令：把后端相对音频路径补成完整 URL，交给音频任务播报。
static void handle_play_audio(const char* command)
{
    if (!command) return;
    // 跳过 "PLAY_AUDIO" 前缀及后面的分隔符（空格/冒号）
    const char* p = command;
    if (strncasecmp(p, "PLAY_AUDIO", 10) == 0) p += 10;
    while (*p == ' ' || *p == ':') p++;
    if (*p == '\0') { Serial.println("[CMD] PLAY_AUDIO 无音频地址"); return; }

    if (strncasecmp(p, "http", 4) == 0) {
        // 后端直接给音频直链：沿用 set_voice 流式播放（兜底路径）
        String url = p;
        Serial.printf("[CMD] 播放远程语音指导(直链): %s\n", url.c_str());
        set_voice(url);
    } else {
        // 后端下发的是“指导文本”而非音频地址：设备端用与“询问天气/本地播报”完全相同的
        // 直连百度 TTS 路径合成并播放（tts_speak → tsn.baidu.com），不经过花生壳隧道，
        // 规避隧道拉流 socket 105 失败导致无声（已实测天气直连百度可正常播报）。
        Serial.printf("[CMD] 语音指导(文本，直连百度 TTS): %s\n", p);
        tts_speak(p);
    }
}

// 解析后端通过 MQTT 推送的命令（NAVIGATE 导航 / WARNING_LIGHT_* 警示灯 / HEADLAMP_* 头灯 / PLAY_AUDIO 语音指导）
static void navigation_handle_mqtt_command(const char* json)
{
    JsonDocument doc;
    if (deserializeJson(doc, json)) { Serial.println("[NAV] MQTT 指令 JSON 解析失败"); return; }
    const char* cmd = doc["command"] | "";
    // NAVIGATE：导航目标（与 HTTP 轮询共用 adopt_target，issuedAt 去重保证重复指令幂等）
    if (strcmp(cmd, "NAVIGATE") == 0) {
        const char* name = doc["name"] | "";
        const char* addr = doc["address"] | "";
        double lat = doc["latitude"] | 0.0;
        double lng = doc["longitude"] | 0.0;
        long long issued = doc["issuedAt"] | 0LL;
        Serial.printf("[NAV] MQTT 收到 NAVIGATE：%s (%.6f,%.6f)\n", addr, lat, lng);
        adopt_target(name, addr, lat, lng, issued);
        return;
    }
    // WARNING_LIGHT_ON/OFF：救援衣/头盔警示灯开关（与 Screen2 UI 开关灯保持同一行为：绿灯亮 / 关闭）
    if (strcmp(cmd, "WARNING_LIGHT_ON") == 0) {
        Serial.println("[CMD] MQTT 收到 WARNING_LIGHT_ON：开灯(绿)");
        led_set_r(0, 255, 0);
        return;
    }
    if (strcmp(cmd, "WARNING_LIGHT_OFF") == 0) {
        Serial.println("[CMD] MQTT 收到 WARNING_LIGHT_OFF：关灯");
        led_off();
        return;
    }
    // PLAY_AUDIO：远程语音指导下发 → 直接语音播报
    if (strncasecmp(cmd, "PLAY_AUDIO", 10) == 0) {
        Serial.printf("[CMD] MQTT 收到 %s\n", cmd);
        handle_play_audio(cmd);
        return;
    }
    Serial.printf("[CMD] MQTT 收到未知命令 %s（忽略）\n", cmd);
}

// ===================== 轮询后端 =====================
// ★ 2026-10-20：401/403 说明设备令牌/权限不对，再每 3 秒握手也没用 ——
//   只会把 30~50KB 的 TLS 内存反复借还、把内部堆切碎，正是"设备内存不足"误报的高发时段。
//   被拒后按端点退避 30s，既省电又保住堆（命令/导航链路本来就依赖令牌正确）。
static unsigned long g_navPollBackoffUntil = 0;
static unsigned long g_cmdPollBackoffUntil = 0;
static const unsigned long AUTH_BACKOFF_MS = 30000UL;

static void poll_navigation(void)
{
    if (!WiFi.isConnected()) return;
    if (g_navPollBackoffUntil && (int32_t)(millis() - g_navPollBackoffUntil) < 0) return;
    // 统一走公网后端 HTTPS（47.97.71.57:8443）。设备空闲堆已优化至 ~107KB，TLS 可行；
    // 旧版因堆 ~61KB 只能走明文且发到本地后端，导致网页离线，现已统一走 HTTPS。
    String p;
    int code = rescueHttpsGet(("/devices/" + String(RESCUE_DEVICE_ID) + "/navigation").c_str(), p);
    if (code == 401 || code == 403) {
        g_navPollBackoffUntil = millis() + AUTH_BACKOFF_MS;
        Serial.printf("[NAV] 导航轮询被拒(%d)，退避 %lus（令牌/权限问题，期间不再握手）\n",
                      code, AUTH_BACKOFF_MS / 1000UL);
        return;
    }
    g_navPollBackoffUntil = 0;
    if (code == HTTP_CODE_NO_CONTENT) {
        // 后端无激活目标（含已取消）：若本地仍导航中则取消
        if (g_navActive) navigation_cancel();
        return;
    }
    if (code != HTTP_CODE_OK) return;
    int js = p.indexOf('{');
    if (js < 0) return;
    JsonDocument doc;
    if (deserializeJson(doc, p.substring(js))) return;
    const char* st = doc["status"] | "";
    if (strcmp(st, "ACTIVE") == 0) {
        long long issued = doc["issuedAt"] | 0LL;   // 毫秒时间戳，必须 64 位避免溢出
        if (issued <= g_navIssuedAt) return;            // 非新目标
        double lat = doc["latitude"] | 0.0;
        double lng = doc["longitude"] | 0.0;
        Serial.printf("[NAV] HTTP 轮询收到目标：%s (%.6f,%.6f) issuedAt=%lld\n",
                      doc["address"] | "", lat, lng, (long long)issued);
        adopt_target(doc["name"] | "", doc["address"] | "", lat, lng, issued);
    } else if (st[0] != '\0') {
        // 明确的非 ACTIVE 状态（如 CANCELLED / INACTIVE）→ 取消导航
        if (g_navActive) navigation_cancel();
    }
}

// ===================== HTTP 轮询待执行命令（不依赖 MQTT/花生壳隧道）=====================
// 固件每 3 秒 GET /api/commands/pending/{deviceId}，收到 PENDING 命令就执行并 ACK。
// 处理 WARNING_LIGHT_ON/OFF → led_set_r(0,255,0) / led_off()。
static void poll_commands(void)
{
    if (!WiFi.isConnected()) return;
    if (g_cmdPollBackoffUntil && (int32_t)(millis() - g_cmdPollBackoffUntil) < 0) return;
    // 统一走公网后端 HTTPS（47.97.71.57:8443）。
    String body;
    int code = rescueHttpsGet(("/commands/pending/" + String(RESCUE_DEVICE_ID)).c_str(), body);
    if (code == 401 || code == 403) {
        g_cmdPollBackoffUntil = millis() + AUTH_BACKOFF_MS;
        Serial.printf("[CMD] 命令轮询被拒(%d)，退避 %lus（令牌/权限问题，期间不再握手）\n",
                      code, AUTH_BACKOFF_MS / 1000UL);
        return;
    }
    g_cmdPollBackoffUntil = 0;
    if (code != HTTP_CODE_OK) return;

    int arrStart = body.indexOf('[');
    if (arrStart < 0) return;
    JsonDocument doc;
    if (deserializeJson(doc, body.substring(arrStart))) return;
    JsonArray arr = doc.as<JsonArray>();
    if (arr.size() == 0) return;

    for (JsonObject cmd : arr) {
        const char* command = cmd["command"] | "";
        const char* reqId   = cmd["requestId"] | "";
        if (command[0] == '\0' || reqId[0] == '\0') continue;

        if (strcmp(command, "WARNING_LIGHT_ON") == 0) {
            Serial.println("[CMD] HTTP 轮询收到 WARNING_LIGHT_ON：开灯(绿)");
            led_set_r(0, 255, 0);
        } else if (strcmp(command, "WARNING_LIGHT_OFF") == 0) {
            Serial.println("[CMD] HTTP 轮询收到 WARNING_LIGHT_OFF：关灯");
            led_off();
        } else if (strncasecmp(command, "PLAY_AUDIO", 10) == 0) {
            handle_play_audio(command);
        } else {
            Serial.printf("[CMD] HTTP 轮询收到未知命令 %s（忽略）\n", command);
        }

        // ACK：标记为 EXECUTED，避免下次轮询重复执行。统一走公网后端 HTTPS。
        String ackBody = String("{\"requestId\":\"") + reqId + "\",\"command\":\"" + command + "\",\"status\":\"EXECUTED\",\"executedAt\":\"2026-01-01T00:00:00+08:00\"}";
        rescueHttpsPost("/commands/ack", ackBody);
    }
}

// ===================== 后台轮询任务 =====================
static void navigation_task(void* arg)
{
    (void)arg;
    for (;;) {
        if (WiFi.isConnected()) {
            // HTTPS 共用 g_netMutex，避免与天气/语音上传抢 SSL 内存
            bool locked = (g_netMutex != NULL) && (xSemaphoreTake(g_netMutex, pdMS_TO_TICKS(8000)) == pdTRUE);
            poll_navigation();
            poll_commands();   // HTTP 轮询待执行命令（警示灯等），不依赖 MQTT
            // 消费 MQTT 入队的导航指令（跨核安全：core1 入队，core0 消费）
            if (g_cmdPending) {
                g_cmdPending = false;
                navigation_handle_mqtt_command(g_cmdBuf);
            }
            // 已收到目标但尚未规划（当初无 GPS 或地理编码失败重试）→ 现在有定位就补规划
            // ★2026-10-17：按 g_planRetryAt 退避，失败后不再每 3 秒打一次高德
            if (g_navActive && g_pending && g_gps_fix &&
                (g_planRetryAt == 0 || (int32_t)(millis() - g_planRetryAt) >= 0)) {
                plan_now();
            }
            if (locked) xSemaphoreGive(g_netMutex);
        }
        vTaskDelay(pdMS_TO_TICKS(3000)); // 每 3 秒轮询一次
    }
}

void navigation_start(void)
{
    // ★ 2026-10-14k：路线点数组改到 PSRAM（省 6.4KB 内部 DRAM）
    if (!g_routePts) g_routePts = (nav_pt_t*)psram_alloc(sizeof(nav_pt_t) * NAV_MAX_ROUTE_PTS);
    Serial.printf("[NAV] 路线点缓冲 %u 字节 @%p（0x3C 开头=PSRAM）\n",
                  (unsigned)(sizeof(nav_pt_t) * NAV_MAX_ROUTE_PTS), (void*)g_routePts);
    static TaskHandle_t hNavTask = NULL;
    xTaskCreatePinnedToCore(navigation_task, "nav_task", 8192, NULL, 3, &hNavTask, 0);
    memDiagRegister("nav_task", hNavTask, 8192);   // 常驻任务，登记后主循环会打它的栈水位
}

// ===================== 主循环刷新 =====================
void navigation_refresh_ui(void)
{
    // ★ 本函数只在 core1（loop）执行，是 ui_Label72（预估路程）的**唯一**操作者（见文件头跨核铁律）。
    //   标签的显/隐与"待复位"标志都在这里消费；core0 的 navigation_task 绝不调用 LVGL。
    //   （2026-10-17：「预估时长」ui_Label71 已从 Screen5 删除，此处不再写它。）
    static bool s_labelsShown = false;

    if (!g_navActive) {
        // 导航已取消（core0 的 navigation_cancel 置 g_navUiReset）或本就未导航：
        // 统一隐藏并复位"预估路程"标签。
        if (s_labelsShown || g_navUiReset) {
            s_labelsShown = false;
            g_navUiReset  = false;
            if (ui_Label72) { lv_label_set_text(ui_Label72, "distant"); lv_obj_add_flag(ui_Label72, LV_OBJ_FLAG_HIDDEN); }
        }
        return;
    }

    // 揭开“预估路程”动态值(ui_Label72)：SquareLine 默认 HIDDEN，
    // 导航进行中显式揭开，让实际距离显示在地图上。
    s_labelsShown = true;
    if (ui_Label72) lv_obj_clear_flag(ui_Label72, LV_OBJ_FLAG_HIDDEN);

    if (g_pending) {
        // ★2026-10-17：无定位 → "等待定位..."；规划连续失败 → "规划失败·重试中"（不再骗人地一直显示"规划中"）
        const char* wait = !g_gps_fix ? "等待定位..." : (g_planErr ? "规划失败·重试" : "规划中...");
        if (ui_Label72) lv_label_set_text(ui_Label72, wait);
        return;
    }

    if (!g_gps_fix) {
        // 无定位也显示全程预估，并提示首步转向
        if (ui_Label72) lv_label_set_text(ui_Label72, fmt_distance(g_routeDistM));
        show_turn_icon(g_stepCount ? g_steps[0].action : 0);
        return;
    }

    // 当前所在路段：取离 GPS 最近(以 GCJ-02 计)的 step 起点
    double curLatG, curLngG;
    wgs84_to_gcj02(g_gps_lat, g_gps_lng, &curLatG, &curLngG);
    int best = 0;
    double bestD = 1e18;
    for (int i = 0; i < g_stepCount; ++i) {
        double d = haversine_m(curLatG, curLngG, g_steps[i].lat, g_steps[i].lng);
        if (d < bestD) { bestD = d; best = i; }
    }
    g_curStep = best;
    show_turn_icon(g_steps[best].action);

    // ===== 导航语音播报（拐点提示） =====
    uint32_t now = millis();
    // 开始导航（首次规划完成且有定位）：播报全程概览
    if (!g_annStarted && !g_pending) {
        g_annStarted = true;
        g_annStep = -2;     // 允许随后播报第一个拐点
        g_annCD = now + 6000;
        char s[64];
        snprintf(s, sizeof(s), "开始导航，全程%s，约%s",
                 fmt_distance(g_routeDistM), fmt_duration(g_routeDurS));
        tts_speak(s);
    }
    // 进入新的一段路 → 播报“前方X米<动作>”（动作取该段终点的下一个转向）
    if (g_annStarted && g_curStep != g_annStep && now > g_annCD) {
        g_annStep = g_curStep;
        g_annCD = now + 8000;
        char buf[64];
        double dlat, gln;
        wgs84_to_gcj02(g_gps_lat, g_gps_lng, &dlat, &gln);
        if (g_curStep + 1 < g_stepCount) {
            int dToTurn = (int)haversine_m(dlat, gln,
                                          g_steps[g_curStep + 1].lat, g_steps[g_curStep + 1].lng);
            snprintf(buf, sizeof(buf), "前方%d米%s", dToTurn, action_cn(g_steps[g_curStep + 1].action));
        } else {
            snprintf(buf, sizeof(buf), "即将到达目的地");
        }
        tts_speak(buf);
    }
    // 到达目的地（末段且距终点 <25 米）
    if (g_curStep == g_stepCount - 1 && g_stepCount > 0) {
        double dlat, gln;
        wgs84_to_gcj02(g_gps_lat, g_gps_lng, &dlat, &gln);
        int dDest = (int)haversine_m(dlat, gln, g_steps[g_curStep].lat, g_steps[g_curStep].lng);
        if (dDest < 25 && now > g_annCD) {
            g_annCD = now + 8000;
            tts_speak("已到达目的地");
            g_annStep = -1;   // 防止重复
        }
    }

    // 剩余距离 = 到当前步起点的距离 + 之后各步距离之和
    // （2026-10-17：剩余时间不再显示，ui_Label71/remainDur 已移除；时间仍用于 TTS 概览播报）
    int remain = (int)haversine_m(curLatG, curLngG, g_steps[best].lat, g_steps[best].lng);
    for (int i = best; i < g_stepCount; ++i) remain += g_steps[i].dist;
    if (ui_Label72) lv_label_set_text(ui_Label72,
            g_routeDistM < 50 ? "目标点重合" : fmt_distance(remain));
}
