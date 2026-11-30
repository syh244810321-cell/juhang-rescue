#include <Arduino.h>
#include <Wire.h>

#include "config.h"
#include "mpu6050.h"

namespace {
constexpr uint8_t MPU6050_ADDRESS = 0x68;
constexpr uint8_t REG_POWER_MGMT_1 = 0x6B;
constexpr uint8_t REG_ACCEL_CONFIG = 0x1C;
constexpr uint8_t REG_GYRO_CONFIG = 0x1B;
constexpr uint8_t REG_ACCEL_XOUT_H = 0x3B;
constexpr uint8_t REG_GYRO_XOUT_H = 0x43;

// Gyro zero-bias calibration: average this many readings taken at rest during
// init. Each reading takes ~1 ms, so 200 samples finishes in well under a
// second. Too few samples leaves bias that makes the tilt filter drift.
constexpr uint32_t CAL_SAMPLES = 200;

bool ready = false;
float gyroBias[3] = {0.0f, 0.0f, 0.0f};

bool writeReg(uint8_t reg, uint8_t value) {
  Wire1.beginTransmission(MPU6050_ADDRESS);
  Wire1.write(reg);
  Wire1.write(value);
  return Wire1.endTransmission() == 0;
}

int16_t readInt16() {
  return static_cast<int16_t>((Wire1.read() << 8) | Wire1.read());
}

// Reads `count` consecutive 16-bit registers starting at `startReg` into out[].
bool readRegs(uint8_t startReg, int16_t* out, size_t count) {
  Wire1.beginTransmission(MPU6050_ADDRESS);
  Wire1.write(startReg);
  if (Wire1.endTransmission(false) != 0) return false;
  if (Wire1.requestFrom(MPU6050_ADDRESS, static_cast<uint8_t>(count * 2)) !=
      static_cast<int>(count * 2)) {
    return false;
  }
  for (size_t i = 0; i < count; ++i) out[i] = readInt16();
  return true;
}

void calibrateGyro() {
  int64_t sum[3] = {0, 0, 0};
  int16_t raw[3];
  uint32_t valid = 0;
  for (uint32_t i = 0; i < CAL_SAMPLES; ++i) {
    if (readRegs(REG_GYRO_XOUT_H, raw, 3)) {
      sum[0] += raw[0];
      sum[1] += raw[1];
      sum[2] += raw[2];
      ++valid;
    }
    delay(1);
  }
  if (valid == 0) return;
  gyroBias[0] = static_cast<float>(sum[0]) / static_cast<float>(valid);
  gyroBias[1] = static_cast<float>(sum[1]) / static_cast<float>(valid);
  gyroBias[2] = static_cast<float>(sum[2]) / static_cast<float>(valid);
  Serial.printf("MPU6050 gyro bias: x=%.1f y=%.1f z=%.1f (dps)\n",
                gyroBias[0] / MPU_GYRO_LSB_PER_DPS,
                gyroBias[1] / MPU_GYRO_LSB_PER_DPS,
                gyroBias[2] / MPU_GYRO_LSB_PER_DPS);
}
}  // namespace

bool initMpu6050() {
  Wire1.begin(PIN_MPU_SDA, PIN_MPU_SCL);
  Wire1.beginTransmission(MPU6050_ADDRESS);
  if (Wire1.endTransmission() != 0) {
    Serial.println("MPU6050 not found. Check VCC/GND/SDA/SCL wiring.");
    return false;
  }

  // Wake from sleep.
  if (!writeReg(REG_POWER_MGMT_1, 0x00)) {
    Serial.println("MPU6050 wake-up failed.");
    return false;
  }
  delay(50);

  // Fall impacts peak at 5-8g; the stock ±2g range saturates at 2g and would
  // clip every real impact. Force ±8g / ±500dps before any sampling.
  if (!writeReg(REG_ACCEL_CONFIG, MPU_ACCEL_RANGE_REG) ||
      !writeReg(REG_GYRO_CONFIG, MPU_GYRO_RANGE_REG)) {
    Serial.println("MPU6050 range configuration failed.");
    return false;
  }

  calibrateGyro();
  ready = true;
  Serial.println("MPU6050 ready (±8g / ±500dps, gyro calibrated).");
  return true;
}

bool mpu6050IsReady() { return ready; }

bool mpu6050Sample(float* ax, float* ay, float* az,
                   float* gx, float* gy, float* gz) {
  // ACCEL_XOUT_H (0x3B) is followed by ACCEL_Y/Z, TEMP_OUT (2 regs), then
  // GYRO_X/Y/Z. A single burst read of 14 bytes (7 int16) grabs all of it.
  int16_t raw[7];
  if (!readRegs(REG_ACCEL_XOUT_H, raw, 7)) return false;

  if (ax) *ax = static_cast<float>(raw[0]) / MPU_ACCEL_LSB_PER_G;
  if (ay) *ay = static_cast<float>(raw[1]) / MPU_ACCEL_LSB_PER_G;
  if (az) *az = static_cast<float>(raw[2]) / MPU_ACCEL_LSB_PER_G;
  // raw[3] is TEMP_OUT_H/L, not used here.
  if (gx) *gx = static_cast<float>(raw[4]) / MPU_GYRO_LSB_PER_DPS - gyroBias[0] / MPU_GYRO_LSB_PER_DPS;
  if (gy) *gy = static_cast<float>(raw[5]) / MPU_GYRO_LSB_PER_DPS - gyroBias[1] / MPU_GYRO_LSB_PER_DPS;
  if (gz) *gz = static_cast<float>(raw[6]) / MPU_GYRO_LSB_PER_DPS - gyroBias[2] / MPU_GYRO_LSB_PER_DPS;
  return true;
}
