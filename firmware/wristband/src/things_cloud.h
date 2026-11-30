#ifndef THINGS_CLOUD_H
#define THINGS_CLOUD_H
#include <ArduinoJson.h>
#include "tempwet.h"
#include "qmc_compass.h"
#include "wifi_ntp.h"
#include <ThingsCloudMQTT.h>

// ============ ThingsCloud 平台参数（自行替换后台复制的值） ============
#define THINGSCLOUD_MQTT_HOST     "sh-5-mqtt.iot-api.com"
#define THINGSCLOUD_DEVICE_ACCESS_TOKEN  "REPLACE_ME"
#define THINGSCLOUD_PROJECT_KEY   "zBe8Gx1A8y"
// 上报间隔 5分钟（免费平台最低30s，这里5分钟安全）
#define MQTT_REPORT_INTERVAL  (5UL * 60 * 1000)
extern float dht_temp;
extern float dht_humi;
extern ThingsCloudMQTT cloudClient;
extern unsigned long mqttReportTimer;

// MQTT连接成功回调
void onMqttConnected();
// 上报全部传感器数据
void publishAllSensorData();
// 仅向救援后端 POST 遥测（HTTP），与 ThingsCloud 解耦，确保设备稳定出现在网页列表
void publishRescueTelemetry();
// 设备上线后向救援后端 POST 各模块自检结果（HTTP /api/sheb），记录「上线后是否启动」
void publishSelfCheck();
// 统一救援后端 HTTPS 辅助（自动跳过堆<70KB 以防 TLS OOM 重启），供遥测/自检/导航/指令共用
//   rescueHttpsPost：返回 HTTP 状态码（>0 成功；0=堆不足/退避中跳过；<0 网络失败）
//   rescueHttpsGet ：返回 HTTP 状态码；HTTP_CODE_OK 时把响应体填入 outBody
//   两者内部已共用「统一后端可达性退避」（指数 5s→15s→30s→60s），退避期内直接返回 0 不建 TLS。
int  rescueHttpsPost(const char* path, const String& body);
int  rescueHttpsGet(const char* path, String& outBody);
// 后端可达性状态（供其它任务自行决定是否拉长轮询间隔；不调用也不影响退避生效）
bool rescueBackendReady();
void rescueBackendReport(int code);
// MQTT循环处理（放loop）
void cloudMqttLoop();

// ============ 救援指挥后端连接参数（与 things_cloud.cpp 共用，集中在此） ============
// 2026-10-16 迁移至学校服务器 120.26.52.141（阿里云 ECS，80/443 备案拦截 → 用 8081 HTTPS）：
//   网页入口 https://120.26.52.141:8081/（自签证书，固件 setInsecure() 兼容）。
//   旧生产机 47.97.71.57:8443 已不可达，全部地址切换至新服务器。
#ifndef RESCUE_API_BASE
#define RESCUE_API_BASE "https://120.26.52.141:8081/api"
#endif
#ifndef RESCUE_API_BASE_HTTP
#define RESCUE_API_BASE_HTTP "https://120.26.52.141:8081/api"
#endif
#ifndef RESCUE_DEVICE_ID
#define RESCUE_DEVICE_ID "clothes_01"
#endif

// 救援后端设备令牌：必须与服务端 RELAY_DEVICE_TOKEN 逐字节一致
// （ApiAccessInterceptor 对 5 条设备路径强制校验 X-Device-Token 头）。
// 固件统一在 rescueHttpsGet/Post 携带此头，使命令轮询（/api/commands/pending）、
// 导航轮询、遥测不再被 401 拦截。远程语音指导依赖此轮询兜底通道送达设备。
// 2026-10-16：经 TAT 登录学校服务器 `docker exec juhang-school-api-1 printenv RELAY_DEVICE_TOKEN` 实测确认。
#ifndef RESCUE_DEVICE_TOKEN
#define RESCUE_DEVICE_TOKEN "REPLACE_ME"
#endif

// RESCUE_MQTT_* —— 救援后端 MQTT broker（经花生壳等内网穿透暴露的公网地址）。
// 设备订阅 rescue/<type>/<id>/command 接收 NAVIGATE 指令（<type> 按设备号前缀推导：
//   clothes_/vest_ → 对应类型，其余 → helmet）；定时向 rescue/<type>/<id>/status 发在线
//   心跳供平台标记在线，并向 rescue/<type>/<id>/telemetry 上报体征/环境/GPS。
// 用 #ifndef 包裹，允许在别处先行定义以避免重复。
// 2026-10-16：MQTT 迁移至学校服务器 mosquitto（Docker juhang-school-mqtt-1，宿主 0.0.0.0:8087→容器1883）。
// 账号 vest01 由服务器侧 mosquitto_passwd 生成，ACL 允许 rescue/# 读写（见 /opt/juhang-rescue/shared/mqtt/）。
#ifndef RESCUE_MQTT_HOST
#define RESCUE_MQTT_HOST "120.26.52.141"
#endif
#ifndef RESCUE_MQTT_PORT
#define RESCUE_MQTT_PORT 8087
#endif
#ifndef RESCUE_MQTT_USER
#define RESCUE_MQTT_USER "vest01"
#endif
#ifndef RESCUE_MQTT_PASS
#define RESCUE_MQTT_PASS "Vest01#juhang2026"
#endif
#endif