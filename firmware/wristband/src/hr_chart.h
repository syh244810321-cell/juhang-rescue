#ifndef HR_CHART_H
#define HR_CHART_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// 心率趋势图（screen3 的 chart3）：记录最近 5 分钟，每分钟一个点
// 数据缓冲从左到右：buf[0] = 5 分钟前（最旧），buf[4] = 最近 1 分钟（最新）
void hr_chart_init(void);         // 在 screen3 创建后调用：配置 chart 并绑定数据源
void hr_chart_attach(void);       // 抗 SquareLine 重导：把“进入 screen3 重初始化心率图”挂到 SCREEN_LOADED
void hr_chart_sample(void);       // 周期调用（约每秒）：累加当前心率，用于本分钟平均
void hr_chart_minute_tick(void);  // 每分钟调用：结算平均心率并左移推入历史
void hr_chart_refresh(void);      // 强制重绘当前历史

#ifdef __cplusplus
}
#endif

#endif  // HR_CHART_H
