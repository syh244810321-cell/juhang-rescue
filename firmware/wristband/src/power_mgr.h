#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// ===================== 低功耗管理 =====================
// 设计前提【佩戴工作态】：绝不进入 light / deep sleep。
// 原因：休眠会停掉 WiFi 与 I2S 麦克风，直接废掉语音唤醒、MQTT 遥测与 SOS 上报，
//       对救援设备是致命功能损失。这里只砍"用户没在用"的可延后开销：
//       ① 背光自动调暗 → 再自动关断（最大单项，实测 100~200mA）
//       ② 闲置时 CPU 240→80MHz（APB 不变，不影响串口/SPI/PWM）
// 联网、4G、传感器采样一律不动，保证 SOS / 遥测 / 语音唤醒始终在线。

// 初始化（在 brightness_init() 之后调用）
void power_mgr_init(void);

// 上报"用户活跃"：由触摸回调调用。刷新闲置计时，并立即唤醒屏幕、恢复 CPU 频率。
void power_mgr_touch(void);

// 主循环每轮调用：依据闲置时长切换背光档位与 CPU 频率。
void power_mgr_tick(void);

// 请求「接下来 ms 毫秒内保持 CPU 全速」（只影响 CPU 频率，不动背光档位）。
// ★ 用途：语音交互全程（录音 → ASR → AI → TTS）都在做 TLS 握手与音频运算，
//   而语音交互并不触摸屏幕 —— 只靠 power_mgr_touch() 覆盖不到，会被降到 80MHz
//   导致 ASR/AI/TTS 明显变慢（实测：开机 30s 后即降频，此后语音全程 80MHz）。
//   调用一次即续期一次：状态机非 IDLE 时每轮调用即可。
void power_mgr_cpu_hold(uint32_t ms);

// 供调试：当前是否处于省电状态（0=正常 1=调暗 2=息屏）
int power_mgr_screen_state(void);

#ifdef __cplusplus
}
#endif
