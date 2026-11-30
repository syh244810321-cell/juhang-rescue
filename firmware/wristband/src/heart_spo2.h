#ifndef HEART_SPO2_H
#include "lvgl.h"
#include "ui.h"
#include <Wire.h>
#include <MAX30105.h>
#include "maxim_algorithm.h"
// ⚠️ 重要：ESP32-S3 启用 OPI PSRAM 后，GPIO 33~37 是 PSRAM 引脚，绝不能当 I2C 用（会毁显存→闪屏/复位）。
// 心率血氧传感器必须接到与罗盘相同的 I2C 总线（GPIO 20/21）。下方 SPO2_SDA/SCL 仅作提示，实际驱动复用 qmcWire(20/21)。
#define SPO2_SDA 20
#define SPO2_SCL 21
#define SAMPLE_FREQ 100
#define SAMPLE_BUF_LEN 500
extern MAX30105 particleSensor;
extern uint16_t heart_data;
extern uint16_t spo2_data;
void spo2_init();
void spo_read_raw();
void refresh_screen3_spo2();
#endif