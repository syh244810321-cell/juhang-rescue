#ifndef SCREEN2_UI_H
#define SCREEN2_UI_H
#include "lvgl.h"
#include <ui.h>
#include <time.h>   // 新增，识别time_t

void refreshScreen2UI(time_t rawTime);
void refreshScreen2NoTime();
void screen2_ensure_clicks(void);   // 抗重导：给“设置”齿轮图补 LV_OBJ_FLAG_CLICKABLE
#endif