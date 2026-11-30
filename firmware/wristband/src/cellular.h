#ifndef CELLULAR_H
#define CELLULAR_H
#include <Arduino.h>

// ============================================================
// 4G 模块驱动（DX-CT511N / 合宙 Air 系列，AT 指令直连 MQTT）
// 用途：作为救援手环的外网冗余通道，保障“遥测上报 + 导航命令接收
//       + 在线心跳”不断线。
// 协议：与现有 rescue_mqtt 完全一致（同一 broker、同一 topic 体系），
//       下行命令统一转发到 navigation_enqueue_command()。
//
// 上电策略（2026-10-06 变更：原 switch4 手动开关已移除）：
//   - 开机自动上电并常驻，不再有手动开关。
//     原因：DX-CT511N 是 4G + GPS 二合一模块，4G 与 GPS 共用同一路供电
//     与同一个 PWRKEY；开关一旦关掉，GPS 也跟着断电，是定位长期 FAIL 的根因。
//   - 上电前先探测模块是否已在运行（发 AT 看有无回音）。已在运行就不再按
//     PWRKEY —— 该类模块 PWRKEY 为电平翻转键，盲目补一发脉冲反而会把
//     已开机的模块关掉。
//
// 与 WiFi 的关系（仿手机）：
//   - 4G 常驻连接，不断开；
//   - 有 WiFi 时主动流量（心跳/遥测）优先走 WiFi，4G 仅作热备；
//   - WiFi 不可用时，主动流量自动改走 4G。
// 注意：模块耗电大（峰值 ~2A），必须独立 DC-DC 供电，不可从 ESP32 3.3V 取。
// ============================================================

// 引脚（避开 strapping 0/45/46 与 PSRAM 域 33-37；不与已用引脚冲突）
#ifndef CELL_RX_PIN
#define CELL_RX_PIN 39          // ESP32-S3 UART2 RX（避开 18/17，那俩是 I2C0/触摸RST）
#endif
#ifndef CELL_TX_PIN
#define CELL_TX_PIN 40          // ESP32-S3 UART2 TX
#endif
#ifndef CELL_PWR_PIN
#define CELL_PWR_PIN 38         // 电源键：拉低约 1s 触发开机；不接可设 -1
#endif
#ifndef CELL_UART_BAUD
#define CELL_UART_BAUD 115200
#endif

void  cellular_init(void);          // setup() 调用：初始化串口并启动“探测→上电”流程
void  cellular_loop(void);          // 主循环每帧调用：非阻塞上电时序 + 建连状态机 + 读下行
bool  cellular_ready(void);         // 4G MQTT 是否就绪（可发消息）
bool  cellular_publish(const char* topic, const char* payload); // 发布（QoS0 fire-and-forget）
void  cellular_subscribe(const char* topic);  // 记下待订阅主题（READY 后自动订阅）
bool  cellular_module_powered(void);          // 模块是否已确认通电（GPS 初始化前可等待它）

#endif
