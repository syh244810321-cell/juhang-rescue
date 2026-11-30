#ifndef QMC_COMPASS
#include "lvgl.h"
#include "ui.h"
#include <Wire.h>
#include "QMC5883LCompass.h"
#define QMC_SDA 20
#define QMC_SCL 21
#define QMC_DRDY 48
extern QMC5883LCompass compass;
extern TwoWire qmcWire;   // 罗盘占用的 I2C 总线1（引脚 QMC_SDA/SCL），对外导出以便其它模块复用同一总线对象
extern int azimuth;
extern char dirBuf[4];
extern bool qmcDataReady;
// 罗盘是否可用（I2C 上探测到应答）。用于设备自检上报「电子罗盘」模块状态。
extern bool qmc_available();
void qmc_init();
void qmc_read();
void refresh_compass_ui();
void qmc_drdy_isr();
#endif