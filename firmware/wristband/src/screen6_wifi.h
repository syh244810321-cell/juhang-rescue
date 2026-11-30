#ifndef SCREEN6_WIFI_H
#define SCREEN6_WIFI_H

#include "lvgl.h"
#include <ui.h>

// 抗 SquareLine 重导：所有 screen6 事件在 ui_init() 之后一次性挂到 ui_* 指针上，
// 后续重导生成的 ui_Screen6.c 只会重建控件，不会丢失我们的事件逻辑。
void screen6_wifi_init(void);

// 每帧轮询：异步扫描结果、连接状态机、连接状态标签刷新
void screen6_wifi_task(void);

// 供 net_task 查询：弹窗打开 / 手动连接进行中时暂停自动重连，避免干扰手动连接
bool wifi_ui_is_busy(void);

// 供 net_task 查询：用户刚手动“断开连接”后置位，期间暂停自动重连（使断开真正生效）
bool wifi_ui_user_disconnected(void);

#endif // SCREEN6_WIFI_H
