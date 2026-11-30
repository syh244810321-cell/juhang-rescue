#include "rescue_mqtt.h"
#include "things_cloud.h"      // RESCUE_MQTT_*, RESCUE_DEVICE_ID
#include "navigation.h"        // navigation_enqueue_command
#include "gps.h"               // g_gps_fix / g_gps_lat / g_gps_lng
#include "ws2812.h"            // WS2812 灯驱动（ledIsOn 实际定义在 ws2812.cpp）
#include "battery.h"           // g_batt_soc（电量百分比）
#include "heart_spo2.h"        // heart_data / spo2_data
#include "cellular.h"          // 4G 冗余通道（WiFi 不可达时启用）
#include <WiFi.h>
#include <PubSubClient.h>
#include <ArduinoJson.h>
#include <time.h>              // gmtime_r：构造 ISO-8601 时间戳

// ledIsOn 在 ws2812.cpp 中定义，ws2812.h 未声明；此处 extern 引入全局灯状态。
extern bool ledIsOn;

// 双通道（仿手机）：WiFi 优先，4G（由 switch4 控制）开启时始终常驻连接，
// 即使 WiFi 在线也不断开 4G；有 WiFi 时主动流量走 WiFi，WiFi 不可用时改走 4G。
// 开关关闭则 4G 彻底断电，退化为纯 WiFi 模式。

static WiFiClient    g_mqttNet;
static PubSubClient  g_mqtt(g_mqttNet);
static char          g_cmdTopic[64];
static char          g_statusTopic[64];
static char          g_telemetryTopic[64];
static unsigned long g_lastConnectTry = 0;
static unsigned long g_lastHeartbeat  = 0;
static unsigned long g_lastTelemetry  = 0;
static IPAddress     g_brokerIP;                   // 预解析的 broker IP（避免 connect 内部同步 hostByName 阻塞调用线程）
static bool          g_dnsResolved   = false;      // 是否已解析到可用 IP
static unsigned long g_lastDnsTry    = 0;          // 上次 DNS 尝试时刻（用于失败退避）
static const unsigned long RECONNECT_MS   = 5000;  // 断线重连节流
static const unsigned long HEARTBEAT_MS   = 15000; // 在线心跳间隔
static const unsigned long TELEMETRY_MS   = 10000; // 体征上报间隔
static const unsigned long DNS_BACKOFF_MS = 60000; // DNS 失败后的长退避，避免频繁阻塞解析

// <type> 推导规则与后端一致：clothes_/vest_ 都归为救援衣 vest，其余 → helmet。
// （后端 NavigationController / ControlController.deviceTypeOf / MqttBridge.subscribeAll
//   均把 clothes_ 映射为 vest；此处若返回 "clothes" 会与后端发布/订阅主题错位，
//   导致 NAVIGATE 收不到、status/telemetry 上报也被后端丢弃。）
static const char* device_type(void)
{
    if (strncmp(RESCUE_DEVICE_ID, "clothes_", 8) == 0) return "vest";
    if (strncmp(RESCUE_DEVICE_ID, "vest_",    5) == 0) return "vest";
    return "helmet";
}

// 主题：rescue/<type>/<id>/{command,status,telemetry}
static void build_topics(void)
{
    const char* type = device_type();
    snprintf(g_cmdTopic,       sizeof(g_cmdTopic),       "rescue/%s/%s/command",   type, RESCUE_DEVICE_ID);
    snprintf(g_statusTopic,    sizeof(g_statusTopic),    "rescue/%s/%s/status",    type, RESCUE_DEVICE_ID);
    snprintf(g_telemetryTopic, sizeof(g_telemetryTopic), "rescue/%s/%s/telemetry", type, RESCUE_DEVICE_ID);
}

// PubSubClient 回调：仅处理 command 主题的消息，转交导航模块解析。
// 注意：回调运行在调用 g_mqtt.loop() 的上下文（主循环 core1），
// 这里只把 JSON 入队，真正的采纳由导航后台任务（core0）执行，避免跨核改状态。
static void mqtt_callback(char* topic, byte* payload, unsigned int len)
{
    if (strstr(topic, "/command") == NULL) return;
    if (len == 0) return;
    char buf[384];
    if (len >= sizeof(buf)) len = sizeof(buf) - 1;
    memcpy(buf, payload, len);
    buf[len] = 0;
    navigation_enqueue_command(buf);
}

// 把 epoch 秒构造为后端要求的 ISO-8601 OffsetDateTime（GMT+8），如 2026-08-14T00:13:35+08:00
// ★ 2026-10-20 修正时区双重偏移：get_epoch_time() 返回的是 NTPClient 加了 GMT_OFFSET(28800) 的
//   "北京时间 epoch"，已经偏移过一次。这里再 +8h 并当 UTC 格式化，会让每条遥测的时间戳比真实
//   北京时间【再快 8 小时】（实测：本机 17:44 上报，网页/库里存成次日 01:44）。
//   故直接按"已是北京时间"来格式化，不再加偏移。
static void append_iso_timestamp(String& s, unsigned long epochSec)
{
    time_t t = (time_t)epochSec;
    struct tm tmv;
    gmtime_r(&t, &tmv);
    char buf[32];
    snprintf(buf, sizeof(buf), "%04d-%02d-%02dT%02d:%02d:%02d+08:00",
             tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday,
             tmv.tm_hour, tmv.tm_min, tmv.tm_sec);
    s += buf;
}

// 通道无关的发布（前向声明：供 publish_telemetry 调用）
static bool net_publish(const char* topic, const char* payload);

// 上报体征/环境/GPS 到 rescue/<type>/<id>/telemetry。
// 后端 TelemetryService.accept 要求 GPS 有效（lat/lng 非 0）才入库；无定位时不发，避免被丢弃。
// 字段名/类型须与后端 TelemetryRequest 完全一致（deviceId/timestamp 必填，其余可缺省）。
static void publish_telemetry(void)
{
    unsigned long now = millis();
    if (now - g_lastTelemetry < TELEMETRY_MS) return;
    g_lastTelemetry = now;

    String iso = "";
    append_iso_timestamp(iso, get_epoch_time());         // 后端 timestamp 用 ISO-8601 字符串

    JsonDocument doc;                                // ArduinoJson v7 风格（与 things_cloud.cpp 一致）
    doc["deviceId"]    = RESCUE_DEVICE_ID;
    doc["timestamp"]    = iso.c_str();
    // 无 GPS 定位时仍上报生命体征/电量/温湿度（lat/lng=0，后端不画地图点但仍记录体征）；
    // 有定位时上报真实 WGS-84 坐标，网页自行转高德。
    doc["latitude"]     = g_gps_fix ? g_gps_lat : 0.0;
    doc["longitude"]    = g_gps_fix ? g_gps_lng : 0.0;
    doc["heading"]      = (double)azimuth;              // 指南针航向角
    if (heart_data > 0) doc["heartRate"] = (int)heart_data;   // 未测到时不发，避免触发“心率异常”误报
    if (spo2_data  > 0) doc["spo2"]      = (int)spo2_data;
    if (!isnan(dht_temp)) doc["temperature"] = dht_temp;       // 环境温湿度
    if (!isnan(dht_humi)) doc["humidity"]    = dht_humi;
    doc["weatherText"] = g_weatherData.todayText[0] ? g_weatherData.todayText : "无数据";
    float wl = atof(g_weatherData.todayLow), wh = atof(g_weatherData.todayHigh);
    if (wl != 0.0) doc["weatherLow"]  = wl;             // 天气（今日）
    if (wh != 0.0) doc["weatherHigh"] = wh;
    doc["windDir"]   = g_weatherData.windDir[0]   ? g_weatherData.windDir   : "";
    doc["windScale"] = g_weatherData.windScale[0] ? g_weatherData.windScale : "";
    doc["lightOn"]   = (bool)ledIsOn;                  // 警示灯开关
    // 电量：未装电池模块（g_batt_ok 假 或 母线电压≈0）时上报 0，避免旧/异常值误导
    doc["battery"]   = (g_batt_ok && g_batt_voltage > 0.5f) ? (int)g_batt_soc : 0;

    char out[512];
    size_t n = serializeJson(doc, out, sizeof(out));
    if (n > 0) {
        if (net_publish(g_telemetryTopic, out)) {
            Serial.printf("[MQTT] 上报遥测 → %s (%d字节)\n", g_telemetryTopic, (int)n);
        } else {
            Serial.println("[MQTT] 遥测发布失败（缓冲区或连接问题）");
        }
    }
}

// 通道无关的发布：优先 WiFi；WiFi 不可达且 4G 开启时走 4G；否则退回 WiFi（多半失败，静默）。
static bool net_publish(const char* topic, const char* payload)
{
    if (WiFi.status() == WL_CONNECTED) return g_mqtt.publish(topic, payload);
    return cellular_publish(topic, payload);   // 无 WiFi 时走常驻的 4G
}

// 周期性任务：在线心跳 + 体征遥测（与通道无关，双通道共用）。
static void service_periodic(void)
{
    unsigned long now = millis();
    if (now - g_lastHeartbeat > HEARTBEAT_MS) {
        g_lastHeartbeat = now;
        // 平台靠 /status 主题消息标记设备在线（payload 含 offline 才标记离线，其余视为在线）
        String hb = "{\"deviceId\":\"" + String(RESCUE_DEVICE_ID) + "\",\"status\":\"online\"}";
        net_publish(g_statusTopic, hb.c_str());
    }
    publish_telemetry();                           // 有 GPS 时上报体征/环境/GPS
}

void rescue_mqtt_init(void)
{
    build_topics();
    g_mqtt.setServer(RESCUE_MQTT_HOST, RESCUE_MQTT_PORT);
    g_mqtt.setCallback(mqtt_callback);
    g_mqtt.setBufferSize(768);                          // 遥测 JSON 较大，放大缓冲
    g_mqtt.setSocketTimeout(3);                         // 关键：MQTT 收发/等 CONNACK 超时 15s→3s，
                                                       // 避免 broker 不可达时 net_task(core0) 长时间阻塞
    Serial.printf("[MQTT] 命令: %s / 心跳: %s / 遥测: %s\n", g_cmdTopic, g_statusTopic, g_telemetryTopic);
}

void rescue_mqtt_loop(void)
{
    bool wifiUp = (WiFi.status() == WL_CONNECTED);
    bool didWifiPeriodic = false;

    // ===================== WiFi 通道（优先，在线则跑 MQTT + 周期任务） =====================
    if (wifiUp) {
        if (!g_mqtt.connected()) {
            unsigned long now = millis();
            if (now - g_lastConnectTry < RECONNECT_MS) {
                // 仍在重连节流中：本帧不连 WiFi，但 4G 仍需下文服务
            } else {
                g_lastConnectTry = now;
                // 预解析 DNS 到 IP：避免 connect() 内部同步 hostByName 在调用线程上阻塞。
                // 本函数现运行于 net_task(core0)，不直接卡屏；预解析并缓存 IP 还能减少对
                // NTP/天气任务的拖延。DNS 失败时跳过 connect，进入长退避，不再反复阻塞。
                if (!g_dnsResolved) {
                    if (now - g_lastDnsTry < DNS_BACKOFF_MS) {
                        // DNS 失败退避期内，本轮不连
                    } else {
                        g_lastDnsTry = now;
                        IPAddress ip;
                        if (WiFi.hostByName(RESCUE_MQTT_HOST, ip) && !(ip == IPAddress(0,0,0,0))) {
                            g_brokerIP = ip;
                            g_dnsResolved = true;
                            g_mqtt.setServer(g_brokerIP, RESCUE_MQTT_PORT); // 用 IP，connect 不再做 DNS
                        } else {
                            Serial.println("[MQTT] DNS 解析失败，退避后重试");
                        }
                    }
                }
                if (g_dnsResolved) {
                    String clientId = "esp32_" + String(RESCUE_DEVICE_ID);
                    g_mqtt.disconnect();   // 释放上一次可能残留的 socket：broker reset 后若不先 stop，旧 fd 会泄漏并累积，最终拖垮所有连接（含 ASR）
                    Serial.printf("[MQTT] 连接 %s:%d (user=%s) ...\n", RESCUE_MQTT_HOST, RESCUE_MQTT_PORT, RESCUE_MQTT_USER);
                    if (g_mqtt.connect(clientId.c_str(), RESCUE_MQTT_USER, RESCUE_MQTT_PASS)) {
                        Serial.printf("[MQTT] 已连接，订阅 %s\n", g_cmdTopic);
                        g_mqtt.subscribe(g_cmdTopic);
                        g_lastHeartbeat = 0;                   // 立即发一次在线心跳
                        g_lastTelemetry = 0;                    // 立即尝试一次遥测
                    } else {
                        Serial.printf("[MQTT] 连接失败 rc=%d\n", g_mqtt.state());
                    }
                }
            }
        }
        if (g_mqtt.connected()) {
            g_mqtt.loop();                                 // 处理收包 + TCP 保活
            service_periodic();                            // 心跳 + 遥测优先走 WiFi
            didWifiPeriodic = true;
        }
    } else {
        g_lastConnectTry = 0;                             // WiFi 恢复后可立即重连
        g_dnsResolved = false;                            // WiFi 恢复后重新解析 DNS
        g_lastDnsTry = 0;
    }

    // ===================== 4G 通道（常驻，无手动开关） =====================
    // 模块开机自动上电后一直保持连接（热备，命令下行随时可达）。
    // 4G 的 command 主题订阅在 cellular_loop 建连后自动完成，无需在此重复。
    cellular_loop();                                  // 维持建连 + 读下行（命令转发 navigation）
    if (!didWifiPeriodic && cellular_ready()) {
        service_periodic();                           // WiFi 不可用时，心跳 + 遥测改走 4G
    }
}

