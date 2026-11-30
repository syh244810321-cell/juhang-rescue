#pragma once
#include <lvgl.h>

// ===== 触摸原始点 =====
// 由 main.cpp 的 my_touchpad_read 在每次 LVGL 轮询时填充（FT6206 支持最多 2 点）。
// 地图屏直接读取这两个点做【双指捏合缩放 / 单指拖动平移】，不依赖 LVGL 单指 indev。
struct touch_pt_t { int16_t x, y; };
#define MAX_TOUCH_PTS 2
extern touch_pt_t g_touchPts[MAX_TOUCH_PTS];
extern uint8_t    g_touchCount;

// ===== 地图屏 API =====
void map_view_init(void);     // setup() 中 ui_init() 之后调用：建地图屏 + 在导航屏加“查看地图”入口
void map_view_refresh(void);  // 主循环 loop() 每帧调用：手势→中心/缩放、刷新自身/目标点/路线、按需拉图
