#ifndef WS2812_H
#define WS2812_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// 基础灯光函数（C/C++ 均可调用，供 UI 库 .c 文件直接引用，无需引入 C++ 头）
void led_init(void);
void led_off(void);
void led_set_r(uint8_t r, uint8_t g, uint8_t b);
void led_breath(uint8_t r, uint8_t g, uint8_t b); // 呼吸灯

#ifdef __cplusplus
}
#endif

// 注意：WS2812 的 Adafruit_NeoPixel 依赖（灯带对象、引脚宏、ledIsOn 状态）
// 全部移到 ws2812.cpp 中，本头文件不引入任何 C++ 库头，
// 因此可被全局 -include 强制注入到任意 .c / .cpp 而不会拖入 Adafruit 依赖。

#endif
