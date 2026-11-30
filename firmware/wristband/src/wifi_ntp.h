#ifndef WIFI_NTP_H
#define WIFI_NTP_H
#include "lvgl.h"
#include <WiFi.h>
#include <WiFiUdp.h>
#include <NTPClient.h>
#include <time.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
// ========== WiFi & NTP 配置 仅声明 ==========
extern const char* NTP_SERVER;
extern const long GMT_OFFSET;
extern const int DAYLIGHT_OFFSET;

// ========== 心知天气配置 【务必替换为你新生成的密钥】 ==========
#define SEN_KEY      "S44vG2NjPKCLpPNf4"
#define CITY_LOC     "wenzhou"
#define SEN_HOST     "api.seniverse.com"
#define WEATHER_REFRESH_INTERVAL 30 * 60 * 1000

// 时分秒结构体
typedef struct {
    int hour;
    int minute;
    int second;
} TimeData;

// 扩展天气结构体
typedef struct {
    char city[16];
    // 今日
    char todayText[32];
    char todayHigh[16];
    char todayLow[16];
    int todayCode;
    // 明天 【补上tomorrowCode】
    char tomorrowText[32];
    char tomorrowHigh[16];
    char tomorrowLow[16];
    int tomorrowCode;
    // 后天
    char afterText[32];
    char afterHigh[16];
    char afterLow[16];
    int afterCode;
    char humidity[16];
    // 实时风况 / 空气质量（由 weather/now.json、air/now.json 补充）
    char windDir[12];     // 风向 如 "东南风"
    char windScale[6];    // 风级 如 "3"
    char airQuality[16];  // 空气质量 如 "良" / "优"
} WeatherData;

extern WeatherData g_weatherData;

// ========== WiFi 凭据持久化（NVS） ==========
// 连接成功后保存 SSID/密码，供下次开机自动连接（见 wifi_ntp.cpp）。
void wifi_credentials_save(const char* ssid, const char* pass);
// 手动断开连接时调用：抹掉已保存凭据，重启后也不再自动连回该网络
void wifi_credentials_clear(void);
// 标记“当前是否应当维持 WiFi 连接”：开机加载到凭据 / 用户主动连接成功 → true；
// 用户手动“断开连接” → false。net_task 仅在该标志为 true 时才允许 WiFi.reconnect()，
// 避免“已主动断开/从未连过”的板子在开机阶段被 WiFi.reconnect() 用 ESP-IDF 残留的
// NVS(sta) 配置块偷偷连回旧网络（见 wifi_ntp.cpp / screen6_wifi.cpp）。
void wifi_set_autoconnect(bool on);
// 读取“应维持连接”开关当前值（screen6_wifi.cpp 在扫描恢复自动重连前用于判断）
bool wifi_is_autoconnect_enabled(void);

unsigned long get_epoch_time(void);
bool update_seniverse_weather(void);
void wifi_ntp_init(void);
void wifi_ntp_task(void);
bool wifi_is_connected(void);
TimeData get_current_time(void);
// 设置静态 DNS（仅覆盖 DNS，IP 仍走 DHCP），须在 WiFi.begin() 之前调用
void wifi_apply_static_dns(void);
// 上层（HTTP/MQTT）持续失败而 WiFi 仍连着时调用：请求强制重连以重新协商 DHCP/DNS（限频）
void wifi_request_reconnect(void);

#endif // WIFI_NTP_H  // 末尾必须加上结束保护