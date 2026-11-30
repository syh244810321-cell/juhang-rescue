#include "brightness.h"

#include <Arduino.h>
#include <Preferences.h>
#include <math.h>       // powf：背光 gamma 校正

#ifndef BRIGHTNESS_BL_PIN
  // 必须与 lib/TFT_eSPI/User_Setup.h 中的 TFT_BL 保持一致
  #define BRIGHTNESS_BL_PIN 4
#endif

#define BL_LEDC_CH      0
#define BL_FREQ         5000U   // PWM 频率(Hz)，高于人耳可闻，避免背光啸叫
#define BL_RES_BITS     8       // 分辨率 8bit => 占空比 0..255
#define BL_MIN_DUTY     20      // 最低亮度档(约 8%)：省电但仍清晰可见
#define BL_MAX_DUTY     255     // 最高亮度档(100%)：阳光下可读
#define BL_DEFAULT_PCT  80      // 首次上电默认亮度
#define BL_GAMMA        2.2f    // ★ 人眼亮度感知指数（见下方说明，想要旧的线性手感改 1.0f）

static int         g_userPct     = BL_DEFAULT_PCT;  // 用户设定值（可落盘）
static int         g_overridePct = -1;              // >=0 表示临时覆盖当前输出（息屏/调暗用）
static Preferences g_prefs;

// 百分比 → 占空比。
// ★ gamma 校正：人眼对亮度的感知是非线性的（近似幂律 2.2），
//   直接用 duty ∝ pct 的线性映射会出现"低亮度段几乎看不出差别、高段变化过猛"，
//   滑块手感与视觉亮度对不上。取 gamma=2.2 后，滑块位置与感知亮度基本线性。
// pct<=0 时返回 floorDuty 由调用方决定：
//   用户档给 BL_MIN_DUTY（防止滑块拉到 0 后黑屏、无法再操作），
//   覆盖档给 0（自动息屏要真正关断背光）。
static uint32_t pctToDuty(int pct, uint32_t floorDuty)
{
    if (pct <= 0) return floorDuty;
    const float g = powf((float)pct / 100.0f, BL_GAMMA);
    return BL_MIN_DUTY + (uint32_t)((float)(BL_MAX_DUTY - BL_MIN_DUTY) * g + 0.5f);
}

static void applyBrightness(void)
{
    const bool  over = (g_overridePct >= 0);
    const int   pct  = over ? g_overridePct : g_userPct;
    ledcWrite(BL_LEDC_CH, pctToDuty(pct, over ? 0U : (uint32_t)BL_MIN_DUTY));
}

void brightness_init(void)
{
    // 接管背光引脚（tft.begin() 已把它拉成数字高电平全亮）
    ledcSetup(BL_LEDC_CH, BL_FREQ, BL_RES_BITS);
    ledcAttachPin(BRIGHTNESS_BL_PIN, BL_LEDC_CH);

    // 读取上次保存的亮度（未保存过则用默认）
    g_prefs.begin("sys", true);
    g_userPct = g_prefs.getInt("brightness", BL_DEFAULT_PCT);
    g_prefs.end();
    if (g_userPct < 0)   g_userPct = 0;
    if (g_userPct > 100) g_userPct = 100;

    g_overridePct = -1;
    applyBrightness();
}

void setBrightnessPercent(int pct)
{
    if (pct < 0)   pct = 0;
    if (pct > 100) pct = 100;
    g_userPct = pct;

    // 息屏（覆盖）期间不打扰当前输出：用户设定值照样记下，唤醒时自然生效
    if (g_overridePct < 0) applyBrightness();
}

void brightnessSetOverride(int pct)
{
    g_overridePct = (pct < 0) ? -1 : (pct > 100 ? 100 : pct);
    applyBrightness();
}

int brightnessGetOutputPercent(void)
{
    return (g_overridePct >= 0) ? g_overridePct : g_userPct;
}

void saveBrightness(void)
{
    g_prefs.begin("sys", false);
    g_prefs.putInt("brightness", g_userPct);
    g_prefs.end();
}

int getBrightnessPercent(void)
{
    return g_userPct;
}
