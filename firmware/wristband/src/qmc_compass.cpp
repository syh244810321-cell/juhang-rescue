#include "qmc_compass.h"
#include <string.h>   // strcmp
// SquareLine 重导会重写 ui.h，导致下面这些图片符号的 LV_IMG_DECLARE 被删掉；
// 但其像素数据 .c 文件仍留在 lib/ui/src，故在此重新声明，使 getDirImgSrc 继续可用。
// （这些声明不属于 ui.h，不会被 SquareLine 覆盖）
extern const lv_img_dsc_t ui_img_1581111293; // 北 N
extern const lv_img_dsc_t ui_img_170163280; // 东北 NE
extern const lv_img_dsc_t ui_img_1238241344; // 东 E
extern const lv_img_dsc_t ui_img_170164305; // 东南 SE
extern const lv_img_dsc_t ui_img_145735064; // 南 S
extern const lv_img_dsc_t ui_img_606961266; // 西南 SW
extern const lv_img_dsc_t ui_img_1702638433; // 西 W
extern const lv_img_dsc_t ui_img_606960241; // 西北 NW
// 独立I2C总线，不和触摸全局Wire冲突
TwoWire qmcWire(1);   // 导出到 qmc_compass.h，供心率模块复用同一总线对象（避免新建同总线 TwoWire 导致 _txBuffer 为 NULL）
QMC5883LCompass compass;
int azimuth = 0;
char dirBuf[4] = "N";
static uint32_t lastReadTick = 0;
static int zeroReadCount = 0;
static uint32_t lastRecoveryTick = 0;   // I2C 总线恢复冷却计时（避免反复折腾总线）
static bool qmc_dead = false;           // 罗盘已确认无应答：停止轮询，避免每秒 requestFrom 刷屏
const uint32_t QMC_READ_INTERVAL = 800;
bool qmc_available() { return !qmc_dead; }
void qmc_init()
{
  qmcWire.begin(QMC_SDA, QMC_SCL);
  qmcWire.setClock(100000);        // 100kHz 标准 I2C
  compass.setWire(qmcWire);
  compass.setADDR(0x0D);
  compass.init();
  compass.setMagneticDeclination(5, 0);
  compass.setSmoothing(8, true);
  // 存在性探测：罗盘在 0x0D 无应答说明本板未接，标记停用，避免后续 compass.read() 每秒刷 requestFrom 错误
  qmcWire.beginTransmission(0x0D);
  if (qmcWire.endTransmission() != 0) {
    qmc_dead = true;
    Serial.println("[QMC] 罗盘未检测到(0x0D 无应答)，停止轮询");
  }
}
// I2C 总线恢复：QMC5883L / MAX3010x（共用 GPIO20/21 总线）异常时可能把 SDA 拉低，
// 导致总线锁死，此后 requestFrom 持续返回 Error -1（罗盘与心率会一起挂、疯狂刷错误）。
// 标准恢复流程：end() 释放外设→手动在 SCL 上产生 9 个脉冲迫使从机释放 SDA→重新 begin+init。
// 注意：TwoWire::begin() 在“已初始化”时会直接跳过 initPins，所以必须先 end() 再 begin() 才能重配引脚。
void i2c_bus_recover()
{
  qmcWire.end();                        // 释放 I2C 外设，引脚回到 GPIO 可控状态
  pinMode(QMC_SDA, INPUT_PULLUP);
  pinMode(QMC_SCL, OUTPUT);             // SCL 由我们手动驱动，给从机补时钟
  if (digitalRead(QMC_SDA) == LOW) {    // 仅当总线确实被拉死时才脉冲恢复
    for (int i = 0; i < 9; i++) {
      digitalWrite(QMC_SCL, HIGH); delayMicroseconds(5);
      digitalWrite(QMC_SCL, LOW);  delayMicroseconds(5);
    }
  }
  qmc_init();                           // 重新 begin（重配引脚为 I2C 功能）+ 初始化罗盘
}
void qmc_read()
{
  uint32_t now = millis();
  if(now - lastReadTick < QMC_READ_INTERVAL) return;
  lastReadTick = now;
  if (qmc_dead) return;            // 罗盘无应答：停止轮询，不再刷 I2C 错误
  compass.read();
  azimuth = compass.getAzimuth();
  compass.getDirection(dirBuf, azimuth);
  // 该库 getDirection 只写 3 个字符、不写结束符，靠 dirBuf[3] 的残留 0 结尾；
  // 且正北/东/南/西返回带前导空格的码（如 "  N"），需手动补结束符并去空格，
  // 否则后续 strcmp("N") 永远不匹配，会显示成 "N 显示两遍N"。
  dirBuf[3] = '\0';
  char* p = dirBuf;
  while (*p == ' ') p++;
  if (p != dirBuf) memmove(dirBuf, p, strlen(p) + 1);
  // 检测传感器是否返回了无效数据（atan2(0,0) + 磁偏角5 = 5°）
  int rawX = compass.getX();
  int rawY = compass.getY();
  if ((rawX == 0 && rawY == 0) || (rawX > -3 && rawX < 3 && rawY > -3 && rawY < 3)) {
    zeroReadCount++;
    if (zeroReadCount >= 5) {
      uint32_t now = millis();
      // 8 秒内只恢复一次：总线锁死时单纯 compass.init() 仍会失败并继续刷错误，
      // 必须做整条总线的 SCL 脉冲恢复；冷却避免反复折腾。
      if (now - lastRecoveryTick > 8000) {
        i2c_bus_recover();
        lastRecoveryTick = now;
      }
      zeroReadCount = 0;
    }
  } else {
    zeroReadCount = 0;
  }
}
// 方位角(0=北,顺时针90=东,180=南,270=西) → 8方向图片，用于 Screen4 的 ui_Image31
// 上=北 下=南 左=西 右=东 左上=西北 左下=西南 右上=东北 右下=东南
const void* getDirImgSrc(int az)
{
    az = ((az % 360) + 360) % 360;          // 归一化到 0..359
    if (az >= 337 || az < 23)  return &ui_img_1581111293; // 北 N
    if (az < 68)               return &ui_img_170163280; // 东北 NE
    if (az < 113)              return &ui_img_1238241344; // 东 E
    if (az < 158)              return &ui_img_170164305; // 东南 SE —— 右下.png
    if (az < 203)              return &ui_img_145735064; // 南 S
    if (az < 248)              return &ui_img_606961266; // 西南 SW
    if (az < 293)              return &ui_img_1702638433; // 西 W
    if (az < 338)              return &ui_img_606960241; // 西北 NW
    return &ui_img_1581111293; // 兜底北
}
// 方向缩写(如 N/NE/E...) → 中文(北/东北/东...)，覆盖 16 方位
static const char* dir_to_cn(const char* d)
{
    if (!strcmp(d, "N"))   return "正北";
    if (!strcmp(d, "NNE")) return "北偏东北";
    if (!strcmp(d, "NE"))  return "东北";
    if (!strcmp(d, "ENE")) return "东偏东北";
    if (!strcmp(d, "E"))   return "正东";
    if (!strcmp(d, "ESE")) return "东偏东南";
    if (!strcmp(d, "SE"))  return "东南";
    if (!strcmp(d, "SSE")) return "南偏东南";
    if (!strcmp(d, "S"))   return "正南";
    if (!strcmp(d, "SSW")) return "南偏西南";
    if (!strcmp(d, "SW"))  return "西南";
    if (!strcmp(d, "WSW")) return "西偏西南";
    if (!strcmp(d, "W"))   return "正西";
    if (!strcmp(d, "WNW")) return "西偏西北";
    if (!strcmp(d, "NW"))  return "西北";
    if (!strcmp(d, "NNW")) return "北偏西北";
    return d;
}
void refresh_compass_ui()
{
    // 仅在指南针页(Screen4)加载后对象才有效；离开页面时对象被置 NULL，跳过以免崩溃
    if (ui_Label33 == NULL || ui_Label34 == NULL || ui_Image31 == NULL) return;
    char angleBuf[32];
    snprintf(angleBuf, sizeof(angleBuf), "%d °", azimuth);
    // 角度写入Label34，使用字符串缓冲区angleBuf
    lv_label_set_text(ui_Label34, angleBuf);
    // 英文方向(ui_Label33)显示“英文\n中文”两行，居中对齐保证上下文字对齐
    // 必须指定中文字体(ui_font_click)，否则默认字体无汉字字形会显示方块
    lv_obj_set_style_text_font(ui_Label33, &ui_font_click, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_text_align(ui_Label33, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN | LV_STATE_DEFAULT);
    char dirLine[48];
    snprintf(dirLine, sizeof(dirLine), "%s\n%s", dirBuf, dir_to_cn(dirBuf));
    lv_label_set_text(ui_Label33, dirLine);
    // 方位角同步映射到 8 方向箭头图，显示在 ui_Image31
    lv_img_set_src(ui_Image31, getDirImgSrc(azimuth));
}