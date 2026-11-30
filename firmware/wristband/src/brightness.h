#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// 初始化背光 PWM（接管 TFT_BL 引脚），并应用上次保存的亮度
void brightness_init(void);

// 设置亮度百分比 0..100（实时调光，不落盘）
void setBrightnessPercent(int pct);

// 将当前亮度保存到 NVS（掉电不丢），建议在滑块松手时调用
void saveBrightness(void);

// 读取当前亮度百分比 0..100（用户设定值）
int getBrightnessPercent(void);

// ★ 临时覆盖输出亮度，用于自动息屏 / 自动调暗：
//     pct  0..100 = 强制按此亮度输出（0 = 背光完全关断，真正省电）
//     pct < 0     = 取消覆盖，恢复到用户设定亮度
// 特点：只改"当前输出"，不修改也不写入 NVS 里的用户设定值，
//       所以息屏唤醒后用户原本的亮度档位原样恢复。
void brightnessSetOverride(int pct);

// 当前实际输出对应的百分比（调试用）
int brightnessGetOutputPercent(void);

#ifdef __cplusplus
}
#endif
