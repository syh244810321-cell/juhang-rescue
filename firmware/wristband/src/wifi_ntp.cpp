#include "wifi_ntp.h"
#include "gps.h"            // gps_reverse_geocode()：GPS 经纬度→高德文字地址（逆地理编码）
#include <HTTPClient.h>
#include <WiFiClientSecure.h>   // weather/HTTPS 需要（心知天气现仅认 HTTPS，明文 http 会被拒）
#include <ArduinoJson.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mem_diag.h"       // 2026-10-15c：任务栈水位取证登记（纯诊断）
#include <Preferences.h>   // NVS：保存/读取上一次成功连接的 WiFi 凭据
#include <esp_heap_caps.h> // heap_caps_get_free_size：TLS 前堆水位监控
extern SemaphoreHandle_t g_netMutex;   // 定义见 ai_chat.cpp；串行化跨核 TLS（天气/ASR/AI 共用 DRAM 堆）
// 网络已迁移到独立 FreeRTOS 任务，以下为跨文件符号声明
extern void cloudMqttLoop();
extern void rescue_mqtt_loop(void);        // 救援后端 MQTT（花生壳隧道）：建连/收指令/心跳/遥测，运行于 net_task
extern void publishRescueTelemetry(void);   // 救援后端 HTTP 遥测直连 POST /api/telemetry
static uint32_t g_lastRescueHttpTick = 0;   // 救援后端 HTTP 遥测：每 10s 直连上报（运行于 net_task，不在主循环）
extern bool audio_is_playing();
extern bool wifi_ui_is_busy();   // screen6_wifi.cpp：弹窗/手动连接进行中时为 true
extern bool wifi_ui_user_disconnected();   // screen6_wifi.cpp：用户刚手动断开连接期间为 true
// 注意：上电会“主动连接”上一次成功连接过的 WiFi（凭据存于 NVS，见 wifi_credentials_*）；
// 首次开机无凭据时，需用户在 screen6 界面输入密码连接一次，之后开机即自动连。
const char* NTP_SERVER    = "ntp.aliyun.com";
const long  GMT_OFFSET    = 28800;
const int   DAYLIGHT_OFFSET = 0;
static WiFiUDP ntpUDP;
static NTPClient timeClient(ntpUDP, NTP_SERVER, GMT_OFFSET, DAYLIGHT_OFFSET);
static uint32_t lastSyncTick = 0;
static uint32_t lastWeatherTick = 0;
static uint32_t wifiReCoolTick = 0; // WiFi重连冷却计时器
const uint32_t NTP_SYNC_INTERVAL = 15UL * 60 * 1000;
const uint32_t WEATHER_RETRY_INTERVAL = 5UL * 60 * 1000;
const uint32_t WIFI_RE_COOL = 3000; // 断开后至少3秒再重试，防频繁连接
// ---- 首次校时/首次天气 未成功前的“快速重试”参数 ----
// 背景 bug：原先 NTP 只在 WiFi 刚连上的那一瞬间试一次（3 次 forceUpdate），
// 若那时 DNS 还没就绪 / UDP123 被路由器挡掉，就要干等 NTP_SYNC_INTERVAL(15min)
// 才会再试；而主界面天气显示又被“已校时”条件挡着，于是表现为
// “WiFi 已连接，但时间和天气全都没有”。故加入未成功前的快速重试 + 服务器轮换。
const uint32_t NTP_RETRY_FAST     = 10UL * 1000;  // 未校时成功：每 10 秒重试
const uint32_t WEATHER_RETRY_FAST = 30UL * 1000;  // 未拉到天气：每 30 秒重试
const uint32_t WEATHER_FIRST_DELAY = 2000;        // 首次天气 TLS 错峰延时：WiFi 刚连上堆碎片高，延后发起避免 SSL OOM
static uint32_t g_weatherDelayUntil = 0;          // 首次天气拉取的最早允许时刻（毫秒）
static bool     g_ntpSynced  = false;   // 是否已成功校时
static bool     g_weatherOk  = false;   // 是否已成功拉到天气
static uint32_t ntpRetryTick = 0;
// 是否“应当维持 WiFi 连接”：开机加载到凭据或用户主动连接成功时为 true；
// 用户手动“断开连接”时置 false。net_task 仅在此为 true 时才允许 WiFi.reconnect()。
// 这是防止“开机被 ESP-IDF 残留 NVS(sta) 配置块偷偷连回旧网络”的关键开关。
static bool     g_autoConnectEnabled = false;
static uint32_t g_reconnFails = 0;   // WiFi 重连连续失败计数（用于兜底强制重协商）
// ---- DNS / 网络层自愈相关 ----
// 背景：WiFi.status()==WL_CONNECTED 但域名解析全部失败（路由器 DNS 抽风 / 公共 DNS 被屏蔽），
// 此时原逻辑因“WiFi 没断”不会触发重连 → 永久卡死离线。故新增上层请求强制重连的机制。
static bool     g_useStaticDns      = true;   // DNS 策略：true=静态公共 DNS，false=走路由器 DHCP DNS
static bool     g_reconnectRequested = false;  // 上层网络持续失败时置位，wifi_ntp_task 消费
static uint32_t g_lastReconnReq      = 0;      // 重连请求限频计时（最多每 60s 一次）
// NTP 服务器轮换列表：单一服务器被墙/超时时自动切换，提升首次校时成功率
static const char* NTP_SERVERS[] = { "ntp.aliyun.com", "ntp1.aliyun.com", "cn.pool.ntp.org", "pool.ntp.org" };
static const uint8_t NTP_SERVER_CNT = sizeof(NTP_SERVERS) / sizeof(NTP_SERVERS[0]);
static uint8_t  ntpSrvIdx = 0;
WeatherData g_weatherData = {0};
// 保护 g_weatherData 跨任务（loop 读 / net_task 写）并发访问
SemaphoreHandle_t weatherMutex = NULL;
// ============ WiFi 凭据持久化（NVS Preferences）============
// 把“上一次成功连接过的网络”保存在 NVS：开机若未连接就主动用它发起连接。
// （用户手动连、或开机引导连，成功后都写这里；首次开机无凭据则需手动连一次。）
static Preferences wifiPrefs;
// 从 NVS 读取保存的 SSID/密码，成功返回 true（ssid 非空）
static bool wifi_credentials_load(char* ssid, char* pass, size_t n)
{
    if(!ssid || !pass || n < 2) return false;
    wifiPrefs.begin("wifi", true);   // read-only
    String s = wifiPrefs.getString("ssid", "");
    String p = wifiPrefs.getString("pass", "");
    wifiPrefs.end();
    if(s.length() == 0 || s.length() >= (int)n) return false;
    strncpy(ssid, s.c_str(), n - 1); ssid[n - 1] = 0;
    strncpy(pass, p.c_str(), n - 1); pass[n - 1] = 0;
    return true;
}
// 保存 SSID/密码到 NVS（供下次开机自动连）。供 screen6_wifi.cpp 调用，故非 static。
void wifi_credentials_save(const char* ssid, const char* pass)
{
    if(!ssid || !*ssid) return;
    wifiPrefs.begin("wifi", false);  // read-write
    wifiPrefs.putString("ssid", ssid);
    wifiPrefs.putString("pass", pass ? pass : "");
    wifiPrefs.end();
}
// 手动“断开连接”时调用：抹掉已保存的该网络凭据，使设备重启后也不会
// 自动连回刚刚被用户主动断开的网络（见 screen6_wifi.cpp on_button3_clicked）。
// 与 screen6_wifi.cpp 中的 g_userDisconnected（运行期抑制自动重连）配合，
// 共同保证“主动断开后不再自动连回该网络”（本次会话 + 跨重启）。
void wifi_credentials_clear(void)
{
    wifiPrefs.begin("wifi", false);  // read-write
    wifiPrefs.remove("ssid");
    wifiPrefs.remove("pass");
    wifiPrefs.end();
}
unsigned long get_epoch_time(void)
{
    return timeClient.getEpochTime();
}
// 尝试校时：成功返回 true。失败则轮换到下一个 NTP 服务器，供下次快速重试使用。
static bool syncNtpRetry()
{
    if(!wifi_is_connected()) return false;
    for(uint8_t i=0; i<2; i++)
    {
        if(timeClient.forceUpdate())
        {
            lastSyncTick = millis();
            if(!g_ntpSynced)
                Serial.printf("[NTP] 校时成功（%s）epoch=%lu\n", NTP_SERVERS[ntpSrvIdx], timeClient.getEpochTime());
            g_ntpSynced = true;
            return true;
        }
        delay(500);
    }
    // 当前服务器两次都超时 → 换下一个，下轮快速重试用新服务器
    ntpSrvIdx = (ntpSrvIdx + 1) % NTP_SERVER_CNT;
    timeClient.setPoolServerName(NTP_SERVERS[ntpSrvIdx]);
    Serial.printf("[NTP] 校时失败，切换服务器 → %s\n", NTP_SERVERS[ntpSrvIdx]);
    return false;
}
// WiFi 连接：开机若未连接且 NVS 中有保存的凭据，则主动 WiFi.begin()（见 wifi_ntp_init）；
// 用户在 screen6 输入密码的连接也走 wifi_ui_start_connect()→WiFi.begin(ssid,pass)，
// 成功后由 screen6_wifi.cpp 调用 wifi_credentials_save() 把该网络存进 NVS，供下次开机自动连。
// ============ 独立网络任务（FreeRTOS）============
// 把 WiFi 连接 / NTP / 天气拉取 / MQTT 全部放到这个后台任务，
// 主循环 loop() 不再调用任何网络阻塞函数，界面与直连传感器得以秒级刷新。
static void net_task(void *arg)
{
    (void)arg;
    // 注意：本任务运行在 core 0。绝不可在此调用 WiFi.begin()（会重建 lwIP
    // 邮箱导致 Invalid mbox 崩溃）。首次连接已在 wifi_ntp_init() 的 setup
    // 上下文（core 1）里发起，这里只轮询状态并做 NTP/天气/MQTT。
    while (1)
    {
        if (!audio_is_playing())    // 语音播报时暂停重活，保证 TTS 流畅
        {
            wifi_ntp_task();
            vTaskDelay(1);           // 让出 CPU：各网络子任务之间都 yield，避免看门狗误杀
            cloudMqttLoop();
            vTaskDelay(1);
            rescue_mqtt_loop();      // 救援后端 MQTT（原误留在主循环，是卡屏根因；现并入 net_task）
            vTaskDelay(1);
            // 救援后端 HTTP 遥测：每 10s 直连 POST /api/telemetry（同步 HTTPS，必须在 net_task 而非主循环）
            // ★ 2026-10-16：本任务的天气/GPS 都持 g_netMutex，唯独这条一直裸跑 ⇒ 会与
            //   ai_worker 的 DeepSeek 握手**真并发**，内部 DRAM 抢不到就整条握手失败
            //   （实证：`esp-sha: Failed to allocate buf memory` / mbedTLS -32512）。
            //   遥测主通道是 MQTT（rescue/vest/.../telemetry，一直正常），这条 HTTP 恒 401，
            //   所以拿不到锁就跳过本轮 —— 不阻塞、不排队，把内部 DRAM 让给 AI/语音。
            if (millis() - g_lastRescueHttpTick > 10000) {
                g_lastRescueHttpTick = millis();
                if (g_netMutex != NULL && xSemaphoreTake(g_netMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
                    publishRescueTelemetry();
                    xSemaphoreGive(g_netMutex);
                } else {
                    Serial.println("[RESCUE] 网络锁忙(与AI/语音/天气TLS互斥)，跳过本轮 HTTP 遥测");
                }
            }
            vTaskDelay(1);
        }
        vTaskDelay(pdMS_TO_TICKS(200));   // 让出 CPU，不空转
    }
}
// 静态DNS：仅覆盖DNS服务器，IP仍走DHCP
// 主223.5.5.5（阿里DNS）/ 备119.29.29.29（腾讯DNSPod）
// 解决路由器DNS解析花生壳域名失败导致MQTT连不上、页面不显示上线的问题。
// g_useStaticDns=false 时改走路由器 DHCP 分配的 DNS，覆盖“公共 DNS 被屏蔽/抽风”的情形。
void wifi_apply_static_dns(void)
{
    if (g_useStaticDns) {
        WiFi.config(INADDR_NONE, INADDR_NONE, INADDR_NONE, IPAddress(223,5,5,5), IPAddress(119,29,29,29));
    } else {
        // 去掉静态 DNS 固定，让路由器 DHCP 下发的 DNS 生效
        WiFi.config(INADDR_NONE, INADDR_NONE, INADDR_NONE, INADDR_NONE, INADDR_NONE);
    }
}

// 由 things_cloud.cpp 在网络层（DNS/HTTP/MQTT）持续失败时调用：请求强制重连以刷新 DNS。
// 限频：最多每 60 秒真正请求一次，避免退避期间反复重连冲击网络。
// 仅在“应维持连接”（开机自动连 / 用户主动连成功）时才允许，用户手动断开的不抢连。
void wifi_request_reconnect(void)
{
    if (!g_autoConnectEnabled) return;
    if (millis() - g_lastReconnReq < 60000) return;
    g_lastReconnReq = millis();
    g_reconnectRequested = true;
}

void wifi_ntp_init(void)
{
    // 顺序至关重要：必须先拉起 lwIP TCP/IP 栈，之后 timeClient.begin() 里的
    // udp.begin() 才能安全使用已建好的消息邮箱；若反过来（先 timeClient.begin
    // 再初始化 WiFi），udp 创建 PCB 时 tcpip_mbox 尚未建立 →
    //   assert failed: tcpip_send_msg_wait_sem Invalid mbox。
    // 站点模式 + 自动重连先开好；随后若 NVS 存有上一次成功连接的网络则主动发起连接
    // （真正的 WiFi.begin 见下方“上电主动连接”块）。用户在 screen6 输入密码的连接也走
    // screen6_wifi.cpp 的 wifi_ui_start_connect → WiFi.begin(ssid,pass)。
    WiFi.mode(WIFI_STA);
    WiFi.persistent(false);         // 关键：不让 Arduino WiFi 库把凭据写进它自己的 NVS。
                                     // 否则会出现“我们的 wifi 命名空间已清，但库的 NVS 里还存着，
                                     // 重启后仍被连回”的怪象。唯一凭据来源是下面的 wifi_credentials_*。
    WiFi.setAutoReconnect(true);    // 连接建立后掉线由 WiFi 驱动自动重连
    // 上电主动连接：若 NVS 存有上一次成功连接的网络，且当前未连，则主动发起连接。
    // 注：wifi_ntp_init() 在 setup（core 1）上下文调用，此处 WiFi.begin() 安全，
    // 不会触发 net_task(core 0) 首次调用才有的 Invalid mbox 崩溃。
    char ssid[64] = {0}, pass[64] = {0};
    if(wifi_credentials_load(ssid, pass, sizeof(ssid)) && ssid[0] && WiFi.status() != WL_CONNECTED)
    {
        wifi_apply_static_dns();   // 开机自动连接前先设静态 DNS，避免路由器 DNS 解析失败
        WiFi.begin(ssid, pass);
        g_autoConnectEnabled = true;   // 开机即“打算连这个网络”，允许后续掉线自动重连
    } else {
        g_autoConnectEnabled = false;  // 无保存凭据：本次会话不主动连任何网络
    }
    timeClient.begin();
    // 初始化空白天气
    strcpy(g_weatherData.todayText, "无数据");
    strcpy(g_weatherData.todayHigh, "--");
    strcpy(g_weatherData.todayLow, "--");
    g_weatherData.todayCode = 4;
    strcpy(g_weatherData.tomorrowText, "无数据");
    strcpy(g_weatherData.tomorrowHigh, "--");
    strcpy(g_weatherData.tomorrowLow, "--");
    g_weatherData.tomorrowCode = 4;
    strcpy(g_weatherData.afterText, "无数据");
    strcpy(g_weatherData.afterHigh, "--");
    strcpy(g_weatherData.afterLow, "--");
    g_weatherData.afterCode = 4;
    if (weatherMutex == NULL) weatherMutex = xSemaphoreCreateMutex();
    // 启动独立网络任务（NTP + 天气 + MQTT 全在里面，绝不阻塞主循环）
    // 栈按 [MEMTASK] 实测砍：声明 10240 时 remain=4916（峰值 5324），砍到 9216 仍留 ~3.9KB 余量。
    static TaskHandle_t hNetTask = NULL;
    xTaskCreatePinnedToCore(net_task, "net_task", 9216, NULL, 3, &hNetTask, 0);
    memDiagRegister("net_task", hNetTask, 9216);   // 常驻任务，登记后主循环会打它的栈水位
}
void wifi_ntp_task(void)
{
    static bool lastWifiState = false;
    bool nowWifi = (WiFi.status() == WL_CONNECTED);
    // === DNS / 网络层自愈 ===
    // 上层（HTTP/MQTT）持续失败而 WiFi 仍显示已连时，说明 DNS 解析已失效（典型“路由器 DNS
    // 抽风 / 公共 DNS 被屏蔽”），但 WiFi.status() 仍为 WL_CONNECTED，原逻辑不会触发重连。
    // 这里主动断线重连刷新 DNS，并轮换 DNS 策略（静态公共 ↔ 路由器 DHCP），覆盖两种故障源。
    if (g_reconnectRequested && nowWifi)
    {
        g_reconnectRequested = false;
        g_useStaticDns = !g_useStaticDns;   // 本次翻转策略，下一轮再由 GOT_IP 沿用
        Serial.printf("[NET] 检测到持续网络层失败，强制重连刷新 DNS（本次 %s DNS）\n",
                      g_useStaticDns ? "DHCP" : "静态公共");
        WiFi.disconnect();                  // 仅断开不重建栈，跨 core0 安全
        wifi_apply_static_dns();            // 重连用新 DNS 策略
        WiFi.reconnect();
        g_reconnFails = 0;
        wifiReCoolTick = millis();
    }
    // 网络状态变化打印
    if(nowWifi != lastWifiState)
    {
        if(nowWifi)
        {
                Serial.printf("[NET] WiFi 已连接 IP=%s，开始校时/拉天气\n", WiFi.localIP().toString().c_str());
                syncNtpRetry();
                g_reconnFails = 0;   // 连上即清零重连失败计数
            // 错峰：WiFi 协议栈/DHCP 刚收尾时堆碎片高，立即 TLS 握手（SSL -32512 历史根因）易失败，
            // 首次天气 HTTPS 延后 WEATHER_FIRST_DELAY 再发起，避免与连接事件回调/NTP 争抢 DRAM。
            g_weatherDelayUntil = millis() + WEATHER_FIRST_DELAY;
            g_weatherOk = false;
            ntpRetryTick = lastWeatherTick = millis();
        }
        else
        {
            Serial.println("[NET] WiFi 断开");
        }
        lastWifiState = nowWifi;
    }
    // 断开必须等冷却时间才允许重连，防止疯狂发包。
    // 注意：本分支运行在 net_task(core 0)，绝不可调 WiFi.begin()（会重建
    // lwIP 邮箱导致 Invalid mbox 崩溃）。改用 WiFi.reconnect() 仅在已初始化的
    // 站点上重新连接，安全跨核。
    if (!nowWifi && millis() - wifiReCoolTick > WIFI_RE_COOL)
    {
        // 弹窗打开或手动连接进行中时不抢连，避免打断用户在 screen6 的连接操作；
        // 用户刚手动“断开连接”期间也不抢连，使断开真正生效（见 screen6_wifi.cpp）。
        if(!wifi_ui_is_busy() && !wifi_ui_user_disconnected() && g_autoConnectEnabled)
        {
            g_reconnFails++;
            // 连续多次重连仍失败：先 disconnect 清掉可能卡死的状态机，再 reconnect 重新关联。
            // 绝不能用 WiFi.begin()（会重建 lwIP 邮箱导致 Invalid mbox 崩溃）；disconnect 仅断开不重建栈，安全跨核。
            if (g_reconnFails % 10 == 0) {
                Serial.printf("[NET] WiFi 重连失败 %lu 次，强制断开后重新关联\n", g_reconnFails);
                WiFi.disconnect();
            }
            WiFi.reconnect();
            wifiReCoolTick = millis();
        }
    }
    // NTP 同步：未成功前每 10 秒快速重试（并轮换服务器），成功后每 15 分钟维持一次。
    // 原实现只有 15 分钟这一档，首次失败就要黑屏等 15 分钟，是“时间一直不出来”的主因。
    if (nowWifi)
    {
        uint32_t ntpInterval = g_ntpSynced ? NTP_SYNC_INTERVAL : NTP_RETRY_FAST;
        if (millis() - ntpRetryTick > ntpInterval)
        {
            ntpRetryTick = millis();
            syncNtpRetry();
        }
    }
    // 天气刷新：未拉到前每 30 秒重试，拿到后每 5 分钟刷新
    if(nowWifi && millis() - lastWeatherTick > (g_weatherOk ? WEATHER_RETRY_INTERVAL : WEATHER_RETRY_FAST)
       && (int32_t)(millis() - g_weatherDelayUntil) >= 0)   // 首次拉取须过错峰延时
    {
        lastWeatherTick = millis();
        bool ok = update_seniverse_weather();
        if(ok && !g_weatherOk) Serial.printf("[天气] 拉取成功：%s %s~%s℃\n",
                                             g_weatherData.todayText, g_weatherData.todayLow, g_weatherData.todayHigh);
        else if(!ok)           Serial.println("[天气] 拉取失败，稍后重试");
        g_weatherOk = ok || g_weatherOk;
    }
    // GPS 逆地理编码：有定位时按节流反查文字地址（自带节流，失败不影响天气/MQTT）。
    // 放在 net_task 里与天气 HTTPS 串行，且内部走 g_netMutex，避免与语音上传抢 SSL 内存。
    gps_reverse_geocode();
}
bool wifi_is_connected(void)
{
    return WiFi.status() == WL_CONNECTED;
}
// 由 screen6_wifi.cpp 调用：标记“是否应当维持 WiFi 连接”。
// 用户主动连接成功 → true（允许掉线后自动重连）；手动“断开连接” → false（彻底不重连）。
void wifi_set_autoconnect(bool on)
{
    g_autoConnectEnabled = on;
}

bool wifi_is_autoconnect_enabled(void)
{
    return g_autoConnectEnabled;
}
TimeData get_current_time(void)
{
    TimeData t;
    t.hour   = timeClient.getHours();
    t.minute = timeClient.getMinutes();
    t.second = timeClient.getSeconds();
    return t;
}
static bool update_seniverse_weather_locked(void);   // 前置声明：天气实际逻辑（持锁调用）
bool update_seniverse_weather(void)
{
    if (!wifi_is_connected())
        return false;
    // ★ 全程持 g_netMutex：天气 HTTPS 与语音 ASR / AI DeepSeek 共用 DRAM 堆，
    // 若不串行，并发 TLS 握手会把堆挤爆（开机日志 SSL -32512 Memory allocation failed）。
    if (g_netMutex == NULL || xSemaphoreTake(g_netMutex, pdMS_TO_TICKS(25000)) != pdPASS) {
        Serial.println("[天气] 获取网络锁失败，跳过本次拉取");
        return false;
    }
    bool ok = update_seniverse_weather_locked();
    xSemaphoreGive(g_netMutex);
    return ok;
}
static bool update_seniverse_weather_locked(void)
{
    if (!wifi_is_connected())
        return false;
    // TLS 前堆水位监控：定位 SSL -32512 根因（free=内部堆总量，internal=DRAM 可用，maxblk=最大连续块）
    Serial.printf("[堆] TLS前 heap=%u internal=%u maxblk=%u\n",
                  (unsigned)ESP.getFreeHeap(),
                  (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                  (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
    // ★ 改用高层 HTTPClient：其内部在等待数据时会周期性 delay(1) 让出 CPU，
    // 避免独立 net_task(core 0) 长时间霸占 CPU 触发 Task Watchdog 崩溃。
    // 同时显式设定连接/读取超时，确保单次调用最坏情况 < 看门狗超时。
    String url = "https://api.seniverse.com/v3/weather/daily.json?key=" + String(SEN_KEY) + "&location=" + String(CITY_LOC) + "&language=zh-Hans&unit=c";
    WiFiClientSecure client;
    client.setInsecure();           // 跳过证书校验（原型用；生产建议内置 CA）
    HTTPClient https;
    https.setConnectTimeout(5000);  // TLS 握手比 TCP 慢，放宽到 5 秒
    https.setTimeout(6000);
    if (!https.begin(client, url))
    {
        Serial.println("[天气] 无法建立 HTTPS 连接（URL 解析/DNS 失败）");
        return false;
    }
    int httpCode = https.GET();
    if (httpCode != HTTP_CODE_OK)
    {
        String payload = https.getString();   // 服务器常在这里返回错误 JSON
        // 截断打印，避免刷屏
        if (payload.length() > 200) payload = payload.substring(0, 200) + "...";
        Serial.printf("[天气] HTTP 错误码=%d 响应=%s\n", httpCode, payload.c_str());
        https.end();
        return false;
    }
    String payload = https.getString();
    https.end();
    int jsonStart = payload.indexOf('{');
    if (jsonStart < 0)
    {
        Serial.printf("[天气] 响应非 JSON：%s\n", payload.substring(0, 200).c_str());
        return false;
    }
    String jsonRaw = payload.substring(jsonStart);
    // ArduinoJson7 标准写法
    JsonDocument doc;
    DeserializationError err = deserializeJson(doc, jsonRaw);
    if (err)
    {
        Serial.printf("[天气] JSON 解析失败：%s\n", err.c_str());
        return false;
    }
    // 心知天气密钥失效/超额时返回 {"status":"failed","status_code":..."}
    if (doc["status"] == "failed")
    {
        const char* msg = doc["status_info"]["description"] | "未知错误";
        Serial.printf("[天气] 服务器拒绝：%s（多为密钥失效或超额）\n", msg);
        return false;
    }
    JsonArray dailyArr = doc["results"][0]["daily"];
    JsonObject today = dailyArr[0];
    JsonObject tomorrow = dailyArr[1];
    JsonObject after = dailyArr[2];
    if (weatherMutex && xSemaphoreTake(weatherMutex, pdMS_TO_TICKS(50)) == pdTRUE)
    {
        // 今日（拷贝长度修正为自身sizeof）
        strlcpy(g_weatherData.todayText, today["text_day"], sizeof(g_weatherData.todayText));
        strlcpy(g_weatherData.todayHigh, today["high"], sizeof(g_weatherData.todayHigh));
        strlcpy(g_weatherData.todayLow, today["low"], sizeof(g_weatherData.todayLow));
        g_weatherData.todayCode = atoi(today["code_day"].as<const char*>());
        // 明天（tomorrowCode已在结构体定义，编译不再报错）
        strlcpy(g_weatherData.tomorrowText, tomorrow["text_day"], sizeof(g_weatherData.tomorrowText));
        strlcpy(g_weatherData.tomorrowHigh, tomorrow["high"], sizeof(g_weatherData.tomorrowHigh));
        strlcpy(g_weatherData.tomorrowLow, tomorrow["low"], sizeof(g_weatherData.tomorrowLow));
        g_weatherData.tomorrowCode = atoi(tomorrow["code_day"].as<const char*>());
        // 后天
        strlcpy(g_weatherData.afterText, after["text_day"], sizeof(g_weatherData.afterText));
        strlcpy(g_weatherData.afterHigh, after["high"], sizeof(g_weatherData.afterHigh));
        strlcpy(g_weatherData.afterLow, after["low"], sizeof(g_weatherData.afterLow));
        g_weatherData.afterCode = atoi(after["code_day"].as<const char*>());
        // 城市（心知天气返回的定位名，如"温州"）
        const char* city = doc["results"][0]["location"]["name"];
        if(city) strlcpy(g_weatherData.city, city, sizeof(g_weatherData.city));
        // 风向/风级（取自 daily 今日；心知 free 版 now.json 不含风况字段）
        strlcpy(g_weatherData.windDir,   today["wind_direction"] | "", sizeof(g_weatherData.windDir));
        strlcpy(g_weatherData.windScale, today["wind_scale"]    | "", sizeof(g_weatherData.windScale));
        xSemaphoreGive(weatherMutex);
    }

    // ---------- 空气质量（air/now.json，免费密钥无权限，尽力而为，失败留空显 "--"） ----------
    char airQuality[16] = {0};
    {
        String u = "https://api.seniverse.com/v3/air/now.json?key=" + String(SEN_KEY)
                 + "&location=" + String(CITY_LOC) + "&language=zh-Hans";
        WiFiClientSecure c3; c3.setInsecure();
        HTTPClient h3; h3.setConnectTimeout(5000); h3.setTimeout(6000);
        if (h3.begin(c3, u)) {
            int c = h3.GET();
            if (c == HTTP_CODE_OK) {
                String p = h3.getString(); h3.end();
                int js = p.indexOf('{');
                if (js >= 0) {
                    JsonDocument d3;
                    if (!deserializeJson(d3, p.substring(js)) && d3["status"] != "failed") {
                        strlcpy(airQuality, d3["results"][0]["air"]["city"]["quality"] | "", sizeof(airQuality));
                        Serial.printf("[天气] 空气质量：%s\n", airQuality);
                    }
                }
            } else { h3.end(); }
        }
    }

    // ---------- 写入空气质量 ----------
    if (weatherMutex && xSemaphoreTake(weatherMutex, pdMS_TO_TICKS(50)) == pdTRUE) {
        strlcpy(g_weatherData.airQuality, airQuality, sizeof(g_weatherData.airQuality));
        xSemaphoreGive(weatherMutex);
    }
    return true;
}