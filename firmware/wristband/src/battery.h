#ifndef BATTERY_H
#define BATTERY_H

#include <stddef.h>   // size_t（batt_str 参数用到）

// 外接电池剩余电量监测（基于 INA219 / MCU-219，I2C）
// ⚠️ 引脚说明（重要）：ESP32-S3 只有 2 个 I2C 控制器，本工程已占满——
//   总线0(Wire, SDA=18/SCL=16)=触摸屏；总线1(qmcWire, SDA=20/SCL=21)=罗盘+心率。
//   因此 INA219 不能单独用 38/40 组新总线，必须并入现有总线之一。
//   本模块挂触摸屏所在总线 Wire(18/16)：硬件上请把 INA219 的 SDA 并到 18、SCL 并到 16
//   （与触摸屏 I2C 同两根线，多挂一个设备；INA219 地址 0x40 ≠ 触摸屏 0x38，不冲突）。

void battery_init(void);            // 配置 INA219（假设 Wire 已在 setup 中 begin）
void battery_update(void);          // 周期采样（内部已节流，loop 每轮调用即可）
bool battery_read(float* voltage, float* current, float* power); // 单次读取（返回是否成功）

float batt_voltage(void);           // 母线电压(V)
float batt_current(void);           // 电流(A)，正=放电 / 负=充电（取决于分流方向）
float batt_power(void);             // 功率(W)
int   batt_soc(void);               // 剩余电量百分比 0~100（按电压估算）
int   batt_remaining_mah(void);     // 剩余容量(mAh) = SoC × 额定容量(2000mAh)
void  batt_str(char* buf, size_t n);// 语音/显示串："电压7.62伏 电流0.41安 剩余76%"

// 全局变量（供其它模块直接读取）
extern float g_batt_voltage;
extern float g_batt_current;
extern float g_batt_power;
extern int   g_batt_soc;
extern bool  g_batt_ok;             // 最近一次采样是否成功（INA219 是否在线）

#endif
