#include "maxim_algorithm.h"
#include <math.h>

/* ★★★★★ 2026-10-12 关键修复 ★★★★★
 *
 * 【症状】血氧读数完全不可信：腕背 83%、模块对着桌面 92%、手指 95%。
 *
 * 【根因】原 dc_removal() 用 uint32_t 承载交流分量：
 *     output[i] = input[i] - dc;              // output 是 uint32_t！
 *     当 input[i] < dc（交流波形的负半周，几乎每帧都有）时发生【无符号下溢】，
 *     结果回绕成 2^32 - (dc - input[i]) ≈ 4.29e9 的巨值。
 *     随后 ac_max 取的是这些巨值的最大值 ⇒ ac_max ≈ 2^32 - (dc - min_input) ≈ 2^32
 *     （因为 (dc - min_input) 只有几十~几百，相对 2^32 可以忽略）。
 *   ⇒ R = (red_ac_max/red_dc)/(ir_ac_max/ir_dc) ≈ (2^32/red_dc)/(2^32/ir_dc) = ir_dc/red_dc
 *   ⇒ 血氧退化成「两通道直流之比」的函数，**与脉搏、与活体完全无关**。
 *
 * 【实测印证】
 *     手指  red_dc=119300  ir_dc=127850 → ir/red=1.072 → 原始84 → 显示95  （日志实测 95）
 *     桌面  red_dc= 91500  ir_dc=105000 → ir/red=1.148 → 原始82 → 显示92  （日志实测 92）
 *     腕背  red_dc=153790  ir_dc=191600 → ir/red=1.246 → 原始78 → 显示88  （实报 83）
 *   三个场景数字不同，纯粹因为「反射光在两波长的比例」不同，而不是血氧不同。
 *
 * 【修复】
 *   ① output 改 int32_t，负值不再下溢；DC 求和用 int64_t 防溢出。
 *   ② AC 幅度改用「去均值波形的 RMS」：单点毛刺不再能抬高幅度估计
 *      （腕背 PI 只有 ~0.1%，峰峰值极易被一两个 ADC 毛刺带偏，RMS 稳定得多）。
 *   ③ R 用标准定义 (AC_red/DC_red)/(AC_ir/DC_ir)，再套 SpO2 = A - B·R。
 *   ④ 加灌注门槛：AC/DC 低于地板直接判无效（不再硬凑一个数字出来）。
 *
 * 【标定】A/B 必须用「医用血氧仪同测」标定！不同硬件/部位系数不同。
 *   方法：贴合稳定后读串口 [SPO2] 行的 rR= 字段，同时记录医用 SpO2，取两点解方程回填 A/B。
 *   现有 110/25 是反射式通用初值，**未标定前只能看趋势，不能当临床值**。
 * ★★★★★★★★★★★★★★★★★★★★★★★★ */

float g_spo2Ratio = 0.0f;   /* 最近一次 R 比值，供上层打印/标定 */

void remove_mean(uint32_t *data, int32_t length)
{
    int32_t i;
    uint32_t mean = 0;
    for(i=0; i<length; i++) mean += data[i];
    mean /= length;
    for(i=0; i<length; i++) data[i] -= mean;
}

void ma4(uint32_t *input, uint32_t *output, int32_t length)
{
    int32_t i;
    for(i=0; i<length-MA4_SIZE; i++)
        output[i] = (input[i]+input[i+1]+input[i+2]+input[i+3])/4;
}

/* 去直流，输出有符号交流波形，返回直流基线 */
float dc_removal(uint32_t *input, int32_t *output, int32_t length)
{
    int64_t sum = 0;
    for (int32_t i = 0; i < length; i++) sum += (int64_t)input[i];
    const int32_t dc = (int32_t)(sum / length);
    for (int32_t i = 0; i < length; i++) output[i] = (int32_t)input[i] - dc;
    return (float)dc;
}

float find_peaks(int32_t *x, int32_t length, int32_t *peaks, int32_t *num_peaks)
{
    *num_peaks = 0;
    float max_val = 0;
    for(int i=1; i<length-1; i++){
        if(x[i]>x[i-1] && x[i]>x[i+1]){
            peaks[(*num_peaks)++] = i;
            if((float)x[i]>max_val) max_val = (float)x[i];
        }
    }
    return max_val;
}

/* 交流分量的稳健幅度：去均值后波形的 RMS */
static float ac_rms(const int32_t *ac, int32_t n)
{
    float s = 0.0f;
    for (int32_t i = 0; i < n; i++) s += (float)ac[i] * (float)ac[i];
    return sqrtf(s / (float)n);
}

/* 灌注地板：AC/DC 低于此认为没有可用脉动（PI ≈ 0.03%）。
 * 腕背实测 PI ≈ 0.09%~0.13%，指尖 ≈ 1%~5%，纯静态（对着桌面/空气）≈ 0.03% 以下。 */
#define PI_ABS_FLOOR 0.0003f
/* DC 地板：低于此说明完全没遮挡 / 模块没接 */
#define DC_ABS_FLOOR 1000.0f

void maxim_heart_rate_and_oxygen_saturation(uint32_t *ir_buffer, int32_t buffer_length,
                                             uint32_t *red_buffer, int32_t *spo2, int8_t *spo2_valid,
                                             int32_t *heart_rate, int8_t *hr_valid)
{
    *hr_valid = 0;
    *spo2_valid = 0;
    *heart_rate = 0;
    *spo2 = 0;
    g_spo2Ratio = 0.0f;

    if (buffer_length < 16 || buffer_length > BUFFER_SIZE) return;

    static int32_t ir_ac[BUFFER_SIZE];
    static int32_t red_ac[BUFFER_SIZE];

    const float ir_dc  = dc_removal(ir_buffer,  ir_ac,  buffer_length);
    const float red_dc = dc_removal(red_buffer, red_ac, buffer_length);
    if (ir_dc < DC_ABS_FLOOR || red_dc < DC_ABS_FLOOR) return;

    const float ir_rms  = ac_rms(ir_ac,  buffer_length);
    const float red_rms = ac_rms(red_ac, buffer_length);

    /* —— 心率：红外通道的峰间隔法（上层 heart_spo2.cpp 有自己的心率，这里仅作备用输出）—— */
    static int32_t peaks[BUFFER_SIZE / 2];
    int32_t num_peaks = 0;
    find_peaks(ir_ac, buffer_length, peaks, &num_peaks);
    if (num_peaks >= 3) {
        float interval_sum = 0;
        for (int i = 1; i < num_peaks; i++) interval_sum += (float)(peaks[i] - peaks[i-1]);
        const float avg_interval = interval_sum / (float)(num_peaks - 1);
        if (avg_interval > 1.0f) {
            const float hr = 60.0f * SAMPLING_FREQ / avg_interval;
            if (hr > 40 && hr < 220) { *heart_rate = (int32_t)hr; *hr_valid = 1; }
        }
    }

    /* —— 血氧 —— */
    const float ir_pi  = ir_rms  / ir_dc;
    const float red_pi = red_rms / red_dc;
    if (ir_pi < PI_ABS_FLOOR || red_pi < PI_ABS_FLOOR) return;   // 无有效灌注，不出值

    const float r = red_pi / ir_pi;      /* R = (AC_red/DC_red)/(AC_ir/DC_ir) */
    g_spo2Ratio = r;

    /* SpO2 = A - B·R（反射式 MAX3010x 通用初值，需用医用血氧仪标定后修正） */
    const float A = 110.0f;
    const float B = 25.0f;
    const float spo2_val = A - B * r;

    if (spo2_val > 60.0f && spo2_val <= 100.0f) {
        *spo2 = (int32_t)spo2_val;
        *spo2_valid = 1;
    }
}
