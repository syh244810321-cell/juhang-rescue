#ifndef RESCUE_MQTT_H
#define RESCUE_MQTT_H

#include <Arduino.h>

// 救援后端 MQTT 客户端（经花生壳等内网穿透访问本地 broker）：
//   - 订阅 rescue/<type>/<id>/command 接收 NAVIGATE 导航指令
//   - 定时向 rescue/<type>/<id>/status 发在线心跳，供平台标记设备在线
//   - 全部走明文 MQTT（端口 1883，非 TLS），不占 SSL 内存，适合内存受限设备
void rescue_mqtt_init(void);   // setup() 调用：配置 broker/主题/回调（不阻塞联网）
void rescue_mqtt_loop(void);   // 由 net_task(core0) 每轮调用：按需建连 + 收包 + 心跳（非阻塞，已迁出主循环以避免卡屏）

#endif
