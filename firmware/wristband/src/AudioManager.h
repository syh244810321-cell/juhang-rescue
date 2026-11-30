#ifndef AUDIOMANAGER_H
#define AUDIOMANAGER_H

#include "Audio.h"
extern Audio audio;

// ===== 功放使能/关断脚（无声根因修复点）=====
// 现象：I2S 数据已送达到引脚（串口 isRunning=true），但喇叭静音。
// 根因：本板功放 MAX98357A 带 SD 脚（Shutdown，低电平有效）。SD=低→功放关断(静音)；SD=高→开启。
//      用户接线 VIN/GND/LRC/BCLK/DIN 五根，SD 未接 → 模块这版没上拉 → SD 悬空停在关断 → 永远静音。
// 用法：
//  方案A(推荐,免烧录): 硬件上把功放 SD 脚直接飞线到 3.3V/VIN，常开即可，AMP_EN_PIN 保持 -1 不用改。
//  方案B(GPIO可控省电): 把 SD 飞线到一个空闲 GPIO(如 GPIO15)，设 AMP_EN_PIN=15，AMP_EN_ACTIVE=HIGH。
//  MAX98357 = SD 高电平开启 → AMP_EN_ACTIVE 必须是 HIGH（切勿填 LOW）。
#define AMP_EN_PIN    -1      // -1 = 不使用使能脚（保留原行为，避免误控其他功能）
#define AMP_EN_ACTIVE HIGH    // MAX98357 SD 高电平开启；若换其他芯片按手册改 LOW/HIGH

void amp_enable(bool on);     // 拉/松功放使能脚
void setupAudio();
void set_voice(const String &audioUrl);
bool audio_is_playing();   // 供主循环判断是否在播报，播报期间暂停后台网络任务
void handleRecognition();

#endif
