#include "things_cloud.h"
#include <WiFi.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <ArduinoJson.h>
#include <cstring>
#include "gps.h"
#include "battery.h"
#include "heart_spo2.h"

// ===== 救援指挥平台后端（炬航）数据桥 =====
// 除上报 ThingsCloud 外，这里把同一份传感器数据 POST 到本地/公网救援后端，
// 以便网页「体征监测」页直接看到心率/血氧/温湿度/天气/灯/指南针/GPS。
// RESCUE_API_BASE / RESCUE_DEVICE_ID 的定义见 things_cloud.h（navigation.cpp 等共用）。

extern bool ledIsOn;  // ws2812.cpp 中的全局灯状态
extern void wifi_request_reconnect(void);   // wifi_ntp.cpp：网络层持续失败时请求强制重连刷新 DNS

ThingsCloudMQTT cloudClient(
  THINGSCLOUD_MQTT_HOST,
  THINGSCLOUD_DEVICE_ACCESS_TOKEN,
  THINGSCLOUD_PROJECT_KEY
);
unsigned long mqttReportTimer = 0;
bool g_mqttConnected = false;   // 仅当 MQTT 真正连上后才允许上报，避免未连时阻塞 connect 卡死看门狗
static unsigned long g_selfCheckTimer = 0;  // 模块自检（HTTP /api/sheb）独立周期定时器，仅依赖 WiFi，不依赖 MQTT

void onMqttConnected()
{
  g_mqttConnected = true;
  cloudClient.executeDelayed(5000, [](){
    publishAllSensorData();
    publishSelfCheck();   // 上线后上报各模块自检结果到后端 sheb 表
  });
}

// ===== 救援后端 HTTPS 上报公共函数（统一 HTTPS，公网后端 47.97.71.57:8443）=====
// 策略：
//  1) 全部走 RESCUE_API_BASE（HTTPS，已用公网 IP 绕过设备端 DNS 解析失败的问题）。
//  2) 堆门槛：HTTPS 走 TLS 需分配 SHA/bignum buf，堆 <70KB 硬闯会 OOM/PANIC 重启，
//     故堆 <70KB 时跳过本次请求，下一周期重试，不阻塞主循环。
//  3) 不再回退到本地明文后端（192.168.1.3:8080）——那会让数据发错地方、网页永远离线。
//
// ===== 统一后端可达性退避（★ 2026-10-14 新增，指数 5s→15s→30s→60s 封顶）=====
// 【为什么需要】后端 47.97.71.57:8443 不可达时，设备有 4 条链路在持续打它：
//     telemetry POST(每 10s，net_task) / sheb POST(每 5min) /
//     navigation GET(每 3s，nav_task) / commands GET(每 3s，nav_task)。
//   每次 TLS 失败要耗 2.5~5s。2026-10-14 实测 160s 内 37 次请求、100% 失败、平均 4.3s 一次
//   （日志 28 行 `-> HTTPS -1`），持续抢占 WiFi/lwIP socket/堆，与语音的 ASR/AI 挤在同一张网上。
//   旧方案只给 telemetry 加了「连续失败 3 次 → 固定静默 15s」，且 GET 那两条链路完全没退避
//   —— 所以洪流依旧（15000ms 静默远短于"3s 轮询 + 2.5~5s 超时"的打点节奏）。
// 【怎么修】把「后端是否可达」收敛为**全局单一状态**，所有 rescueHttps* 请求共享：
//   任一请求网络失败 → 全体进入退避，间隔按连续失败次数指数递增；任一请求成功 → 全体立即恢复。
//   这样一处修复覆盖全部 4 条链路，且以后新增调用自动继承，不会再有"漏加退避"的链路。
static const unsigned long g_backoffStepMs[] = { 5000UL, 15000UL, 30000UL, 60000UL };
static int           g_backoffFails  = 0;   // 连续失败次数（0=健康，1 起算）
static unsigned long g_backoffUntil  = 0;   // 静默截止时刻（millis）
static unsigned long g_backoffCurMs  = 0;   // 当前退避时长（仅用于日志）

// 请求前调用：退避期内返回 false，调用方应直接跳过（不建 TLS、不刷日志）
bool rescueBackendReady()
{
  return (millis() >= g_backoffUntil);
}

// 请求后回报结果，统一维护退避状态。
//   code > 0  → 后端活着（含 4xx/5xx：说明链路通，只是业务码不对）→ 立即解除退避
//   code == 0 → 本地跳过（堆不足），与后端可达性无关 → 不计失败
//   code < 0  → 网络/TLS 失败（HTTPClient 返回 -1）→ 累加退避
void rescueBackendReport(int code)
{
  if (code > 0) {
    if (g_backoffFails) Serial.printf("[RESCUE] 后端恢复（此前连续失败 %d 次），退避解除\n", g_backoffFails);
    g_backoffFails = 0; g_backoffUntil = 0; g_backoffCurMs = 0;
    return;
  }
  if (code == 0) return;                       // 本地跳过，不代表后端挂了
  if (g_backoffFails < 4) g_backoffFails++;
  int idx = g_backoffFails - 1; if (idx > 3) idx = 3;
  g_backoffCurMs = g_backoffStepMs[idx];
  g_backoffUntil = millis() + g_backoffCurMs;
  Serial.printf("[RESCUE] 后端不可达(第 %d 次)，退避 %lus（期间跳过全部后端请求）\n",
                g_backoffFails, g_backoffCurMs / 1000UL);
}

// 内部：已确保堆充足时，做一次 HTTPS POST，返回 HTTP 状态码
static int rescueHttpsPostImpl(const char* url, const String& body)
{
  Serial.printf("[RESCUE] POST %s (HTTPS)\n", url);
  WiFiClientSecure client;
  client.setInsecure();              // 后端证书为 Let's Encrypt/自签，ESP32 跳过校验
  client.setHandshakeTimeout(5000);
  client.setTimeout(5000);
  HTTPClient https;
  https.setConnectTimeout(5000);
  https.setTimeout(5000);
  int code = 0;
  if (https.begin(client, url)) {
    https.addHeader("Content-Type", "application/json");
    https.addHeader("X-Device-Token", RESCUE_DEVICE_TOKEN);   // 2026-10-16：命令/导航轮询被 ApiAccessInterceptor 401 拦截的根因修复
    code = https.POST(body);
    https.end();
  } else {
    Serial.println("[RESCUE]   https.begin 失败");
  }
  Serial.printf("[RESCUE]   -> HTTPS %d\n", code);
  return code;
}

// 对外：POST path 到救援后端（自动统一退避 + 堆门槛），返回 HTTP 状态码（0=跳过）
int rescueHttpsPost(const char* path, const String& body)
{
  if (!rescueBackendReady()) return 0;     // 退避期内静默跳过：不建 TLS、不打日志（否则每 3s 刷屏）
  if (ESP.getFreeHeap() < 70000) {
    Serial.printf("[RESCUE] heap=%u <70KB，跳过 HTTPS POST(防 OOM)\n", (unsigned)ESP.getFreeHeap());
    return 0;
  }
  String url = String(RESCUE_API_BASE) + path;
  int code = rescueHttpsPostImpl(url.c_str(), body);
  rescueBackendReport(code);
  return code;
}

// 对外：GET path 到救援后端（自动统一退避 + 堆门槛），返回 HTTP 状态码；HTTP_CODE_OK 时填充 outBody
int rescueHttpsGet(const char* path, String& outBody)
{
  outBody = "";
  if (!rescueBackendReady()) return 0;     // 退避期内静默跳过（同上）
  if (ESP.getFreeHeap() < 70000) {
    Serial.printf("[RESCUE] heap=%u <70KB，跳过 HTTPS GET(防 OOM)\n", (unsigned)ESP.getFreeHeap());
    return 0;
  }
  String url = String(RESCUE_API_BASE) + path;
  Serial.printf("[RESCUE] GET %s (HTTPS)\n", url.c_str());
  WiFiClientSecure client;
  client.setInsecure();
  client.setHandshakeTimeout(5000);
  client.setTimeout(5000);
  HTTPClient https;
  https.setConnectTimeout(5000);
  https.setTimeout(6000);
  int code = 0;
  if (https.begin(client, url)) {
    https.addHeader("X-Device-Token", RESCUE_DEVICE_TOKEN);   // 2026-10-16：命令轮询(/api/commands/pending) 401 根因修复
    code = https.GET();
    if (code == HTTP_CODE_OK) outBody = https.getString();
    https.end();
  } else {
    Serial.println("[RESCUE]   https.begin 失败");
  }
  Serial.printf("[RESCUE]   -> HTTPS %d\n", code);
  rescueBackendReport(code);
  return code;
}

static int postRescueJson(const char* path, JsonDocument& doc)
{
  String body;
  serializeJson(doc, body);
  return rescueHttpsPost(path, body);
}

// 把全量体征 POST 到救援后端 POST /api/telemetry
// 设备开机连上网就发心跳（让网页显示"已连接"）；GPS 定位后位置才有意义，后端会刷新地图
void publishRescueTelemetry()
{
  if (WiFi.status() != WL_CONNECTED) { Serial.println("[RESCUE] telemetry skip: WiFi not connected"); return; }
  time_t now = get_epoch_time();
  if (now < 1700000000) {
    // 未校时不再跳过：仍发心跳保活包（时间占位 1970），让后端标记在线，
    // 打断“重启→NTP未校→telemetry skip→永久离线”的死锁。GPS/体征缺失不影响在线判定。
    Serial.println("[RESCUE] telemetry: NTP 未校时，仍发心跳保活包（时间占位1970）");
  }
  // GPS 未定位时仍发心跳：lat/lng 发 0，后端只更新在线状态不写轨迹
  bool hasGps = g_gps_fix && !(g_gps_lat == 0.0 && g_gps_lng == 0.0);
  struct tm* t = gmtime(&now);
  char ts[32];
  snprintf(ts, sizeof(ts), "%04d-%02d-%02dT%02d:%02d:%02d+08:00",
           t->tm_year + 1900, t->tm_mon + 1, t->tm_mday, t->tm_hour, t->tm_min, t->tm_sec);

  JsonDocument doc;
  doc["deviceId"] = RESCUE_DEVICE_ID;
  doc["timestamp"] = ts;
  doc["latitude"]  = hasGps ? g_gps_lat : 0.0;
  doc["longitude"] = hasGps ? g_gps_lng : 0.0;
  doc["heading"] = (double)azimuth;
  doc["heartRate"] = heart_data;
  doc["spo2"] = spo2_data;
  doc["temperature"] = dht_temp;
  doc["humidity"] = dht_humi;
  doc["weatherText"] = g_weatherData.todayText;
  doc["weatherLow"] = atof(g_weatherData.todayLow);
  doc["weatherHigh"] = atof(g_weatherData.todayHigh);
  doc["windDir"] = g_weatherData.windDir;
  doc["windScale"] = g_weatherData.windScale;
  doc["lightOn"] = ledIsOn;
  doc["battery"] = (g_batt_ok && g_batt_voltage > 0.5f) ? g_batt_soc : 0;

  int code = postRescueJson("/telemetry", doc);
  // 退避/恢复已统一由 rescueBackendReport() 维护（见文件顶部说明），此处只处理"真网络失败"的重连请求。
  // code<0 才是网络/TLS 真失败；code==0 是本地跳过（退避中或堆不足），不该触发重连。
  if (code < 0) wifi_request_reconnect();   // WiFi 仍连着但连不上后端 → 请求强制重连刷新 DNS（内部限频 60s）
}

void publishAllSensorData()
{
  JsonDocument doc;
  doc["temperature"] = dht_temp;
  doc["humidity"] = dht_humi;

  char sendBuf[256];
  serializeJson(doc, sendBuf);
  cloudClient.reportAttributes(sendBuf);

  // 同步推送到救援指挥后端
  publishRescueTelemetry();
}

// 设备上线（MQTT 连上、已校时）后，把各传感器/模块自检结果 POST 到救援后端 /api/sheb；
// 同时由 cloudMqttLoop 每 MQTT_REPORT_INTERVAL 周期重报，覆盖开机那一刻尚未就绪的模块。
// 后端 sheb 表用中文列名记录「设备上线后各模块是否启动」；JSON 字段用英文，后端映射。
// 注意：本工程即救援衣(clothes_01)，含 温湿度/心率血氧/电量/GPS/电子罗盘 五类传感器；
// 摄像头/陀螺仪/光敏传感器为头盔端模块，救援衣无实物，统一报「未装」，由头盔固件另行上报。
void publishSelfCheck()
{
  if (WiFi.status() != WL_CONNECTED) { Serial.println("[RESCUE] selfcheck skip: WiFi not connected"); return; }
  time_t now = get_epoch_time();
  if (now < 1700000000) { Serial.println("[RESCUE] selfcheck skip: time not synced (NTP)"); return; }

  struct tm* t = gmtime(&now);
  char ts[32];
  snprintf(ts, sizeof(ts), "%04d-%02d-%02dT%02d:%02d:%02d+08:00",
           t->tm_year + 1900, t->tm_mon + 1, t->tm_mday, t->tm_hour, t->tm_min, t->tm_sec);

  bool thOk  = !isnan(dht_temp) && !isnan(dht_humi);
  bool hrOk  = (heart_data > 0) && (spo2_data > 0);
  bool batOk = g_batt_ok;
  bool gpsOk = g_gps_fix;
  bool cmpOk = qmc_available();   // 电子罗盘：I2C 探测到应答即视为已启动

  JsonDocument doc;
  doc["deviceId"] = RESCUE_DEVICE_ID;
  doc["tempHumiditySensor"] = thOk  ? "OK" : "FAIL";
  doc["heartRateSpo2Sensor"] = hrOk ? "OK" : "FAIL";
  doc["batteryModule"]      = batOk ? "OK" : "FAIL";
  doc["gps"]                = gpsOk ? "OK" : "FAIL";
  doc["compass"]            = cmpOk ? "OK" : "FAIL";  // 电子罗盘（航向）
  doc["camera"]             = "未装";   // 救援衣无摄像头（头盔端）
  doc["gyroscope"]          = "未装";   // 救援衣无陀螺仪（头盔端）
  doc["lightSensor"]        = "未装";   // 救援衣无独立光敏（头盔端）
  doc["warningLight"]       = ledIsOn ? "OK" : "FAIL";  // 警示灯（灯带）开关状态
  doc["recordTime"]         = ts;

  String url = String(RESCUE_API_BASE) + "/sheb";
  Serial.printf("[RESCUE] sending self-check to %s as %s (th=%s hr=%s bat=%s gps=%s compass=%s)\n",
                url.c_str(), RESCUE_DEVICE_ID,
                thOk ? "OK" : "FAIL", hrOk ? "OK" : "FAIL", batOk ? "OK" : "FAIL", gpsOk ? "OK" : "FAIL", cmpOk ? "OK" : "FAIL");
  int code = postRescueJson("/sheb", doc);
  Serial.printf("[RESCUE] POST /sheb -> HTTP %d\n", code);
  // 退避/恢复由 rescueBackendReport() 统一维护，此处无需重复处理
}


void cloudMqttLoop()
{
  if(wifi_is_connected())
  {
    cloudClient.loop();
  }
  // 定时上报：仅当 WiFi 与 MQTT 均已连上才上报，避免未连时触发阻塞 connect 卡死看门狗
  if(millis() - mqttReportTimer > MQTT_REPORT_INTERVAL)
  {
    mqttReportTimer = millis();
    if(wifi_is_connected() && g_mqttConnected)
    {
      publishAllSensorData();
      publishSelfCheck();   // 周期重报各模块自检（含电子罗盘），覆盖开机那一刻尚未就绪的模块
    }
  }
  // 模块自检周期上报：仅依赖 WiFi 已连，不依赖 MQTT。
  // 后端 rescue.mqtt.enabled=false 时设备 MQTT 连不上，若把自检绑在 MQTT 块里就永远发不出；
  // 这里独立成 HTTP 周期任务，确保即使没开 MQTT，设备也能每 MQTT_REPORT_INTERVAL 把各模块
  // 自检结果（含电子罗盘）POST 到 /api/sheb，使网页自检面板实时刷新。
  // g_selfCheckTimer 初始为 0，WiFi 一连上即触发首次上报（上线即报），之后每 5 分钟重报。
  if(wifi_is_connected() && millis() - g_selfCheckTimer > MQTT_REPORT_INTERVAL)
  {
    g_selfCheckTimer = millis();
    publishSelfCheck();
  }
}

void onMQTTConnect()
{
}
