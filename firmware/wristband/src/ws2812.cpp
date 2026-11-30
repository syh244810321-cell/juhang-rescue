#include "ws2812.h"
#include <Adafruit_NeoPixel.h>

// 配置引脚+灯珠数量（仅 C++ 侧使用，不进头文件）
#define WS2812_PIN 47
#define WS2812_NUM 30    // 根据你灯带实际灯珠数修改

Adafruit_NeoPixel strip(WS2812_NUM, WS2812_PIN, NEO_GRB + NEO_KHZ800);
bool ledIsOn = false; // 全局灯状态
static uint32_t breathTimer = 0;
static uint8_t brightness = 0;
static int dir = 1;

void led_init()
{
  strip.begin();
  strip.clear();
  strip.show();
  ledIsOn = false; // 上电默认关灯
}

void led_off()
{
  strip.clear();
  strip.show();
  ledIsOn = false;
}

void led_set_r(uint8_t r, uint8_t g, uint8_t b)
{
  for(uint16_t i=0; i<WS2812_NUM; i++){
    strip.setPixelColor(i, r, g, b);
  }
  strip.show();
  ledIsOn = true;
}

// 优化呼吸：只有灯打开时才运行
void led_breath(uint8_t r, uint8_t g, uint8_t b)
{
  if(!ledIsOn) return; // 开关关闭直接跳过呼吸
  uint32_t now = millis();
  if(now - breathTimer < 50) return;
  breathTimer = now;
  brightness += dir;
  if(brightness >= 255) dir = -1;
  if(brightness <= 0) dir = 1;
  uint8_t br = map(brightness, 0, 255, 0, r);
  uint8_t bg = map(brightness, 0, 255, 0, g);
  uint8_t bb = map(brightness, 0, 255, 0, b);
  led_set_r(br, bg, bb);
}