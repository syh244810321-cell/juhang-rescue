#include "battery.h"
#include <Arduino.h>    // Serial
#include <Wire.h>

// ===== 可调参数（按你实际模块 / 电池修改）=====
#define INA_ADDR        0x40    // MCU-219 默认地址（ADDR 引脚接地）。若接了上拉变 0x41/42/43 请改
#define INA_RSHUNT      0.10f   // 分流电阻(Ω)。MCU-219 常见 0.1Ω；如你模块不同请改此值
#define INA_MAX_CURRENT 3.0f    // 电流量程上限(A)。±320mV/0.1Ω≈±3.2A，取 3.0 留余量；越大分辨率越低
// 母线电压量程固定 32V（足够覆盖 7.4V / 11.1V 锂电池）

// ===== 用户电池规格（实测参数，照此校准）=====
//   标称 7.4V = 2S 锂电（单节 3.7V×2），满电 8.4V（4.2V×2）/ 放电截止 6.0V（3.0V×2）
//   额定容量 2000mAh（用于估算剩余 mAh，见 batt_remaining_mah）
//   ⚠️ 电压估算法在“带载”时会因线损/内阻略降，属正常；要更准需库仑计数（当前未做）
#define BATT_V_FULL       8.40f   // 满电（2S，4.2V/节）
#define BATT_V_EMPTY      6.00f   // 截止（2S，3.0V/节）
#define BATT_CAPACITY_MAH 2000    // 额定容量（仅用于剩余 mAh 显示，不影响百分比曲线）

// 采样节流（ms）
#define BATT_SAMPLE_MS 1000

// INA219 寄存器地址
#define REG_CONFIG    0x00
#define REG_SHUNT     0x01
#define REG_BUS       0x02
#define REG_POWER     0x03
#define REG_CURRENT   0x04
#define REG_CALIB     0x05

// 复用触摸屏所在 I2C 总线（Wire，SDA=18/SCL=16）
#define INA_Wire Wire

// ===== 状态 =====
static float g_calLsb = 0;
float g_batt_voltage = 0;
float g_batt_current = 0;
float g_batt_power   = 0;
int   g_batt_soc     = 0;
bool  g_batt_ok      = false;
static uint32_t s_lastRead = 0;
static uint32_t s_lastLog  = 0;
static bool  g_batt_dead   = false;   // INA219 已确认无应答：停止轮询，避免每秒 requestFrom 刷屏
static int   s_failCnt    = 0;        // 运行期连续读取失败计数，超阈值则停用

static bool writeReg(uint8_t reg, uint16_t val)
{
    INA_Wire.beginTransmission(INA_ADDR);
    INA_Wire.write(reg);
    INA_Wire.write((uint8_t)(val >> 8));
    INA_Wire.write((uint8_t)(val & 0xFF));
    return INA_Wire.endTransmission() == 0;
}

static bool readReg(uint8_t reg, uint16_t* val)
{
    INA_Wire.beginTransmission(INA_ADDR);
    INA_Wire.write(reg);
    if (INA_Wire.endTransmission(false) != 0) return false;   // 重复起始，不释放总线
    if (INA_Wire.requestFrom((int)INA_ADDR, 2) != 2) return false;
    uint8_t hi = INA_Wire.read();
    uint8_t lo = INA_Wire.read();
    *val = ((uint16_t)hi << 8) | lo;
    return true;
}

void battery_init(void)
{
    // 运行期计算校准值（改 RSHUNT / MAX_CURRENT 即生效，无需手算）
    float currentLsb = INA_MAX_CURRENT / 32768.0f;
    uint16_t cal = (uint16_t)(0.04096f / (currentLsb * INA_RSHUNT));
    if (cal < 1) cal = 1;

    // CONFIG：BRNG=32V, PG=±320mV(增益1), BADC/SADC=12bit×1sample, MODE=shunt+bus 连续
    uint16_t config = 0;
    config |= (1 << 13);            // BRNG = 1 → 32V
    config |= (0b011 << 9);         // PG   = ±320mV
    config |= (0b011 << 6);         // BADC = 12-bit, 1 sample
    config |= (0b011 << 3);         // SADC = 12-bit, 1 sample
    config |= (0b111);              // MODE = shunt + bus, continuous

    // Wire 已在 setup 的 Wire.begin(18,16) 初始化，这里不再 begin，避免重置触摸屏总线
    bool ok = writeReg(REG_CONFIG, config);
    if (ok) ok = writeReg(REG_CALIB, cal);

    // 关键校验：配置写成功后必须实际读一次，防止 I2C 被拉高导致"假 ACK"。
    // 若读失败或电压不在 3V~20V 合理区间，则判定为未安装，停用电池监测。
    float v = 0, i = 0, p = 0;
    if (ok) ok = battery_read(&v, &i, &p);
    if (ok && (v < 3.0f || v > 20.0f)) ok = false;

    g_calLsb = currentLsb;
    g_batt_ok = ok;
    if (!ok) {
        g_batt_dead = true;   // 初始化即无应答/读数异常：标记停用，避免后续每秒刷 requestFrom 错误
        g_batt_soc = 0;       // 清零，避免旧值被误报
    }
    Serial.printf("[BAT] INA219 %s (首读电压 %.2fV), CAL=0x%04X, I_LSB=%.1fuA\n",
                  ok ? "初始化成功" : "初始化失败(检查接线/地址)",
                  v, cal, currentLsb * 1e6f);
}

bool battery_read(float* voltage, float* current, float* power)
{
    uint16_t busRaw = 0, curRaw = 0, powRaw = 0;
    if (!readReg(REG_BUS, &busRaw))     return false;
    if (!readReg(REG_CURRENT, &curRaw)) return false;
    if (!readReg(REG_POWER, &powRaw))   return false;

    // 母线电压：LSB 4mV，位于 bit[15:3]；bit1=转化完成，bit0=溢出(忽略)
    float v = ((busRaw >> 3) & 0x1FFF) * 4.0f / 1000.0f;
    // 电流：经校准后 = raw × Current_LSB（有符号，正负取决于分流方向）
    float i = (int16_t)curRaw * g_calLsb;
    // 功率：Power_LSB = 20 × Current_LSB
    float p = (float)powRaw * 20.0f * g_calLsb;

    if (voltage) *voltage = v;
    if (current) *current = i;
    if (power)   *power   = p;
    return true;
}

// 电压 → 剩余电量百分比（2S 锂电放电曲线查表插值；比纯线性更贴近真实 SoC）。
// 数据点取自标准 Li-ion 每节开路电压→SoC（满 4.2V/截止 3.0V），带载时测得电压偏低会略偏保守，属正常。
static int voltage_to_soc(float v)
{
    // 母线电压(V) → SoC(%)，从小到大（2S = 单节电压×2）
    static const float vTbl[] = {6.00f, 6.60f, 7.00f, 7.20f, 7.40f, 7.60f, 7.80f, 8.00f, 8.20f, 8.40f};
    static const float sTbl[] = { 0.0f, 10.0f, 20.0f, 30.0f, 45.0f, 60.0f, 70.0f, 80.0f, 90.0f, 100.0f};
    if (v <= vTbl[0]) return 0;
    if (v >= vTbl[9]) return 100;
    for (int i = 0; i < 9; i++) {
        if (v <= vTbl[i+1]) {
            float t = (v - vTbl[i]) / (vTbl[i+1] - vTbl[i]);
            return (int)(sTbl[i] + t * (sTbl[i+1] - sTbl[i]) + 0.5f);
        }
    }
    return 100;
}

void battery_update(void)
{
    uint32_t now = millis();
    if (now - s_lastRead < BATT_SAMPLE_MS) return;   // 内部节流，loop 每轮调用即可
    s_lastRead = now;
    if (g_batt_dead) return;                         // INA219 已确认无应答：停止轮询，不再刷屏

    float v = 0, i = 0, p = 0;
    if (battery_read(&v, &i, &p) && v >= 3.0f && v <= 20.0f) {
        g_batt_voltage = v;
        g_batt_current = i;
        g_batt_power   = p;
        g_batt_soc     = voltage_to_soc(v);
        g_batt_ok      = true;
        s_failCnt = 0;
    } else {
        g_batt_ok = false;   // 采样失败：INA219 可能掉线，保留上次数值不刷新
        g_batt_soc = 0;      // 掉线期间电量显示 0，避免旧/异常值误导
        if (++s_failCnt >= 5) { g_batt_dead = true; Serial.println("[BAT] INA219 持续无应答，已停用电池监测"); }
    }

    // 每 5 秒串口打印一次，方便现场“观察”剩余电量
    if (now - s_lastLog > 5000) {
        s_lastLog = now;
        if (g_batt_ok)
            Serial.printf("[BAT] 电压 %.2fV  电流 %.3fA  功率 %.2fW  剩余 %d%%\n",
                          g_batt_voltage, g_batt_current, g_batt_power, g_batt_soc);
        else
            Serial.println("[BAT] 读取失败（INA219 未响应，检查 SDA/SCL 是否并到 18/16、地址 0x40）");
    }
}

float batt_voltage(void) { return g_batt_voltage; }
float batt_current(void) { return g_batt_current; }
float batt_power(void)   { return g_batt_power; }
int   batt_soc(void)     { return g_batt_soc; }
int   batt_remaining_mah(void) { return (g_batt_soc * BATT_CAPACITY_MAH) / 100; }  // 剩余容量(mAh)

void batt_str(char* buf, size_t n)
{
    if (!g_batt_ok) { snprintf(buf, n, "电量检测未就绪"); return; }
    float mag = g_batt_current < 0 ? -g_batt_current : g_batt_current;
    snprintf(buf, n, "电压%.2f伏 电流%.2f安 剩余百分之%d",
             g_batt_voltage, mag, g_batt_soc);
}
