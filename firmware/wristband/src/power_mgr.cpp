#include "power_mgr.h"

#include <Arduino.h>
#include "brightness.h"

// ===================== 策略参数（可直接改这里调手感） =====================
#define PWR_DIM_AFTER_MS       30000UL   // 无操作 30s → 背光降到暗档
#define PWR_DIM_PCT            15        // 暗档亮度（%）：仍能看清，功耗约降 90%
#define PWR_OFF_AFTER_MS       60000UL   // 无操作 60s → 背光完全关断（省 150mA）
#define PWR_CPU_DOWN_AFTER_MS  30000UL   // 无操作 30s → CPU 降到低频档
#define PWR_CPU_LOW_MHZ        80        // ⚠️ 不得低于 80：WiFi 与 APB 外设要求 ≥80MHz
#define PWR_CPU_HIGH_MHZ       240

// ===================== 内部状态 =====================
enum PwrScreenState { SCR_ON = 0, SCR_DIM, SCR_OFF };

static volatile uint32_t g_lastActiveMs = 0;       // 最近一次用户活跃时刻
static volatile uint32_t g_cpuHoldUntil = 0;       // 保持全速的截止时刻（power_mgr_cpu_hold 续期）
static int               g_scrState     = SCR_ON;  // 当前背光档位
static int               g_cpuMhz       = PWR_CPU_HIGH_MHZ;

// ⚠️ 只在 240 / 80 两档之间切换：这两档的 APB 时钟都是 80MHz，
//    所以 UART 波特率、SPI 刷屏速率、LEDC PWM 频率都不受影响，无需重新配置外设。
//    （若切到 40MHz，APB 会变成 40MHz → 串口直接乱码，故不使用。）
static void cpuSet(int mhz)
{
    if (mhz == g_cpuMhz) return;
    if (setCpuFrequencyMhz((uint32_t)mhz)) {
        g_cpuMhz = mhz;
    }
    Serial.printf("[PWR] CPU -> %u MHz (APB %u MHz)\n",
                  (unsigned)getCpuFrequencyMhz(),
                  (unsigned)(getApbFrequency() / 1000000U));
}

void power_mgr_init(void)
{
    g_lastActiveMs = millis();
    g_cpuHoldUntil = 0;
    g_scrState     = SCR_ON;
    g_cpuMhz       = (int)getCpuFrequencyMhz();
    Serial.printf("[PWR] 低功耗已启用: %us 调暗到 %d%% / %us 息屏 / %us 降频到 %dMHz\n",
                  (unsigned)(PWR_DIM_AFTER_MS / 1000UL), PWR_DIM_PCT,
                  (unsigned)(PWR_OFF_AFTER_MS / 1000UL),
                  (unsigned)(PWR_CPU_DOWN_AFTER_MS / 1000UL), PWR_CPU_LOW_MHZ);
}

void power_mgr_touch(void)
{
    g_lastActiveMs = millis();
    if (g_scrState != SCR_ON) {
        g_scrState = SCR_ON;
        brightnessSetOverride(-1);      // 取消临时覆盖 → 恢复用户设定亮度
        cpuSet(PWR_CPU_HIGH_MHZ);       // 交互期恢复全速
        Serial.println("[PWR] 触摸唤醒");
    }
}

// 语音等「不触摸屏幕但很吃 CPU」的场景：接下来 ms 毫秒内保持 240MHz。
// 只影响 CPU 频率，不动背光档位/息屏计时（说话时不必强制亮屏）。
void power_mgr_cpu_hold(uint32_t ms)
{
    g_cpuHoldUntil = millis() + ms;
}

void power_mgr_tick(void)
{
    const uint32_t idle = millis() - g_lastActiveMs;   // uint32 减法，溢出安全

    // ---------- ① 背光档位 ----------
    int want = SCR_ON;
    if      (idle >= PWR_OFF_AFTER_MS) want = SCR_OFF;
    else if (idle >= PWR_DIM_AFTER_MS) want = SCR_DIM;

    if (want != g_scrState) {
        g_scrState = want;
        if (want == SCR_OFF) {
            brightnessSetOverride(0);              // 背光真正关断（duty=0）
            Serial.println("[PWR] 超时息屏（背光关闭，触摸即亮）");
        } else if (want == SCR_DIM) {
            brightnessSetOverride(PWR_DIM_PCT);    // 降档但仍可读
            Serial.println("[PWR] 超时调暗");
        }
    }

    // ---------- ② CPU 频率 ----------
    // ★ 语音/网络重活期间即使长时间不触摸也保持全速（见 power_mgr_cpu_hold 说明）。
    //   有符号差比较，对 millis() 回绕安全。
    const bool hold = (int32_t)(g_cpuHoldUntil - millis()) > 0;
    cpuSet((idle >= PWR_CPU_DOWN_AFTER_MS && !hold) ? PWR_CPU_LOW_MHZ : PWR_CPU_HIGH_MHZ);
}

int power_mgr_screen_state(void)
{
    return g_scrState;
}
