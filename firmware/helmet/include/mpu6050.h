#pragma once

// Low-level MPU6050 driver on Wire1 (second I2C bus, pins from config.h).
// Owned exclusively by the fall_detector task after init; the main loop must
// not read the bus directly.
//
// The driver forces the accelerometer to ±8g (stock default ±2g saturates at
// 2g and makes any impact detection above that impossible) and calibrates the
// gyro zero-bias at init so the complementary tilt filter does not drift.

bool initMpu6050();
bool mpu6050IsReady();

// Reads accelerometer (g) and gyro (dps), both bias-compensated. Returns false
// if the sensor is absent or the bus transaction failed.
bool mpu6050Sample(float* ax, float* ay, float* az,
                   float* gx, float* gy, float* gz);
