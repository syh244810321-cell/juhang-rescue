#include "fall_detector.h"

#include <Arduino.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <math.h>

#include "config.h"
#include "mpu6050.h"

namespace {
enum FallStage { STAGE_IDLE, STAGE_FREE_FALL, STAGE_IMPACT };

constexpr int TASK_STACK = 4096;
constexpr unsigned long TELEMETRY_MS = 1000;
// Arduino.h already defines RAD_TO_DEG as a macro, so use a distinct name.
constexpr float RAD2DEG = 57.29577951308232f;

volatile bool s_fallPending = false;
volatile float s_tiltDeg = 0.0f;
volatile FallStage s_stage = STAGE_IDLE;

unsigned long lastFallAt = 0;  // also drives the re-arm cooldown
unsigned long lastTelemetryAt = 0;
unsigned long stageStartMs = 0;
// After the impact the helmet must stay tilted AND still for this long before
// the fall is confirmed (see FALL_STILL_DWELL_MS). A bump that makes the wearer
// keep moving (high gyro) never confirms.
unsigned long stillDwellMs = 0;
float roll = 0.0f;
float pitch = 0.0f;
bool filterInit = false;

const char* stageName(FallStage stage) {
  switch (stage) {
    case STAGE_FREE_FALL: return "free_fall";
    case STAGE_IMPACT: return "impact";
    default: return "idle";
  }
}

void updateDetector(float ax, float ay, float az,
                    float gx, float gy, float gz, float dtS) {
  const float mag = sqrtf(ax * ax + ay * ay + az * az);
  // Angular speed: a real fall ends with the wearer lying still (low gyro); a
  // bump that makes you keep moving keeps |gyro| high and never confirms.
  const float gyroMag = sqrtf(gx * gx + gy * gy + gz * gz);

  // Tilt via a complementary filter: the accelerometer gives the long-term
  // angle, the gyroscope the fast/instantaneous rotation. (gx/gy here are in
  // dps after bias compensation; the sign convention assumes the helmet is
  // worn upright with the Z axis up — verify and flip if the sensor is
  // mounted sideways.)
  const float accRoll = atan2f(ay, az) * RAD2DEG;
  const float accPitch = atan2f(-ax, sqrtf(ay * ay + az * az)) * RAD2DEG;
  if (!filterInit) {
    roll = accRoll;
    pitch = accPitch;
    filterInit = true;
  } else {
    roll = FALL_FILTER_ALPHA * (roll + gx * dtS) + (1.0f - FALL_FILTER_ALPHA) * accRoll;
    pitch = FALL_FILTER_ALPHA * (pitch + gy * dtS) + (1.0f - FALL_FILTER_ALPHA) * accPitch;
  }
  s_tiltDeg = fmaxf(fabsf(roll), fabsf(pitch));

  const unsigned long nowMs = millis();

  // Three-stage fall state machine (free fall -> impact -> sustained tilt),
  // the only trigger. Skipped during the re-arm cooldown so one event does
  // not re-trigger. A bump or running typically lacks the free-fall phase, so
  // it stays in IDLE and never fires — this is intentional.
  if (nowMs - lastFallAt < FALL_COOLDOWN_MS) return;

  switch (s_stage) {
    case STAGE_IDLE:
      if (mag < FALL_FREE_FALL_TH_G) {
        s_stage = STAGE_FREE_FALL;
        stageStartMs = nowMs;
      }
      break;
    case STAGE_FREE_FALL:
      if (nowMs - stageStartMs > FALL_FREE_FALL_TIMEOUT_MS) {
        s_stage = STAGE_IDLE;
      } else if (mag > FALL_IMPACT_TH_G) {
        s_stage = STAGE_IMPACT;
        stageStartMs = nowMs;
        stillDwellMs = 0;
      }
      break;
    case STAGE_IMPACT:
      if (nowMs - stageStartMs > FALL_IMPACT_TIMEOUT_MS) {
        s_stage = STAGE_IDLE;
        stillDwellMs = 0;
      } else if (gyroMag < FALL_STILL_GYRO_DPS) {
        // Still after the impact: keep counting until FALL_STILL_DWELL_MS
        // elapses. NO tilt requirement (user pick) — a vertical drop whose
        // helmet stays upright (tilt < 60°) previously never confirmed.
        if (stillDwellMs == 0) stillDwellMs = nowMs;
        if (nowMs - stillDwellMs >= FALL_STILL_DWELL_MS) {
          s_stage = STAGE_IDLE;
          lastFallAt = nowMs;  // start the cooldown
          s_fallPending = true;
          Serial.printf("Fall confirmed: tilt=%.0f deg, impact=%.2fg\n",
                        s_tiltDeg, mag);
        }
      } else {
        stillDwellMs = 0;
      }
      break;
  }
}

void fallDetectTask(void* argument) {
  (void)argument;
  if (!mpu6050IsReady()) {
    Serial.println("fall_detector: MPU6050 not ready; task disabled.");
    vTaskDelete(NULL);
    return;
  }

  float ax, ay, az, gx, gy, gz;
  int64_t lastSampleUs = esp_timer_get_time();
  for (;;) {
    if (mpu6050Sample(&ax, &ay, &az, &gx, &gy, &gz)) {
      const int64_t nowUs = esp_timer_get_time();
      const float dtS =
          static_cast<float>(nowUs - lastSampleUs) / 1000000.0f;
      lastSampleUs = nowUs;
      updateDetector(ax, ay, az, gx, gy, gz, dtS);

      if (FALL_TELEMETRY_ENABLED &&
          millis() - lastTelemetryAt >= TELEMETRY_MS) {
        lastTelemetryAt = millis();
        const float mag = sqrtf(ax * ax + ay * ay + az * az);
        Serial.printf(
            "{\"device_id\":\"helmet_01\",\"sensor\":\"fall\",\"state\":\"%s\","
            "\"tiltDeg\":%.0f,\"accelG\":%.2f}\n",
            stageName(s_stage), static_cast<float>(s_tiltDeg), mag);
      }
    }
    vTaskDelay(pdMS_TO_TICKS(FALL_SAMPLE_MS));
  }
}
}  // namespace

bool fall_detector_init(void) {
  if (!mpu6050IsReady()) return false;
  if (xTaskCreate(fallDetectTask, "fall_detect", TASK_STACK, NULL, 2, NULL) !=
      pdPASS) {
    Serial.println("fall_detector: task creation failed.");
    return false;
  }
  Serial.println("fall_detector: task started (50 Hz).");
  return true;
}

bool fall_detector_consume_pending(void) {
  const bool value = s_fallPending;
  s_fallPending = false;
  return value;
}

void fall_detector_trigger_pending(void) {
  lastFallAt = millis();  // start the cooldown so a real fall does not re-arm
  s_fallPending = true;
}

float fall_detector_tilt_deg(void) { return s_tiltDeg; }

const char* fall_detector_state_name(void) { return stageName(s_stage); }
