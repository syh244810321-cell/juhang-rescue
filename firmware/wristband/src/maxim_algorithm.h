#ifndef MAXIM_ALGORITHM_H
#define MAXIM_ALGORITHM_H
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define BUFFER_SIZE 500
#define MA4_SIZE 4
#define SAMPLING_FREQ 100

/* 最近一次算出的 R 比值 = (AC_red/DC_red)/(AC_ir/DC_ir)，供上层诊断/标定打印 */
extern float g_spo2Ratio;

void remove_mean(uint32_t *data, int32_t length);
void ma4(uint32_t *input, uint32_t *output, int32_t length);
/* 去直流并输出【有符号】交流波形；返回直流基线。
 * ⚠️ output 必须是 int32_t（旧版用 uint32_t 承载负值会下溢成 4.29e9，见 .c 文件顶部说明） */
float dc_removal(uint32_t *input, int32_t *output, int32_t length);
float find_peaks(int32_t *x, int32_t length, int32_t *peaks, int32_t *num_peaks);
void maxim_heart_rate_and_oxygen_saturation(uint32_t *ir_buffer, int32_t buffer_length,
                                             uint32_t *red_buffer, int32_t *spo2, int8_t *spo2_valid,
                                             int32_t *heart_rate, int8_t *hr_valid);

#ifdef __cplusplus
}
#endif
#endif
