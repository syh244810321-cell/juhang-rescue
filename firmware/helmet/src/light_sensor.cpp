#include <Arduino.h>
#include <Wire.h>

#include "config.h"
#include "light_sensor.h"

namespace {
constexpr uint8_t BH1750_ADDRESS = 0x23;
constexpr uint8_t BH1750_CONTINUOUS_HIGH_RES_MODE = 0x10;
constexpr unsigned long READ_INTERVAL_MS = 1000;

bool ready = false;
unsigned long lastReadAt = 0;
float lastLux = 0.0f;
bool darkEnvironment = false;
unsigned long darkReadStreak = 0;
}

bool initLightSensor() {
  Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL);
  Wire.beginTransmission(BH1750_ADDRESS);
  if (Wire.endTransmission() != 0) {
    Serial.println("BH1750 not found. Check VCC/GND/SDA/SCL wiring.");
    return false;
  }

  Wire.beginTransmission(BH1750_ADDRESS);
  Wire.write(BH1750_CONTINUOUS_HIGH_RES_MODE);
  ready = Wire.endTransmission() == 0;
  Serial.println(ready ? "BH1750 ready." : "BH1750 mode setup failed.");
  return ready;
}

void updateLightSensor() {
  if (!ready || millis() - lastReadAt < READ_INTERVAL_MS) return;
  lastReadAt = millis();

  const uint8_t bytes = Wire.requestFrom(BH1750_ADDRESS, static_cast<uint8_t>(2));
  if (bytes != 2) {
    Serial.println("BH1750 read failed.");
    return;
  }

  const uint16_t raw = (static_cast<uint16_t>(Wire.read()) << 8) | Wire.read();
  lastLux = raw / 1.2f;
  if (darkEnvironment && lastLux >= HEADLAMP_OFF_LUX) {
    // Bright again: switch off immediately (no debounce needed to recover).
    darkEnvironment = false;
    darkReadStreak = 0;
  } else if (!darkEnvironment) {
    // Must read dark for HEADLAMP_DARK_DEBOUNCE_READS consecutive reads (1 s
    // apart) before the headlamp auto mode turns on, so a brief shadow or
    // bridge underpass does not flash the lamp.
    if (lastLux <= HEADLAMP_ON_LUX) {
      if (++darkReadStreak >= HEADLAMP_DARK_DEBOUNCE_READS) {
        darkEnvironment = true;
        darkReadStreak = 0;
      }
    } else {
      darkReadStreak = 0;
    }
  }

  const char* state = darkEnvironment ? "dark" : "bright";
  Serial.printf("{\"device_id\":\"helmet_01\",\"sensor\":\"light\",\"lux\":%.1f,\"state\":\"%s\"}\n", lastLux, state);
}

bool isDarkEnvironment() {
  return darkEnvironment;
}

float currentLux() {
  return lastLux;
}
bool lightSensorIsReady() { return ready; }
