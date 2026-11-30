#include "device_reporting.h"
#include <Arduino.h>
#include <ArduinoJson.h>
#include <time.h>
#include "cloud_relay.h"
#include "ct511n.h"
#include "edge_media.h"
#include "helmet_network.h"
#include "light_sensor.h"
#include "mpu6050.h"
#include "mqtt_secrets.h"
#include "platform_http.h"
#include "signal_strip.h"
#include "voice/voice_controller.h"

namespace {
void reportingTask(void*) {
  vTaskDelay(pdMS_TO_TICKS(10000));
  uint32_t lastAttempt = 0;
  bool reported = false;
  for (;;) {
    const uint32_t nowMs = millis();
    if (isNetworkConnected() && voice_controller_get_state() == VOICE_STATE_IDLE &&
        (!lastAttempt || nowMs - lastAttempt >= (reported ? 60000UL : 10000UL))) {
      const time_t now = time(nullptr);
      if (now >= 1700000000) {
        lastAttempt = nowMs;
        tm local{}; localtime_r(&now, &local);
        char timestamp[32]; strftime(timestamp, sizeof(timestamp), "%Y-%m-%dT%H:%M:%S+08:00", &local);
        float lat = 0, lon = 0;
        JsonDocument check;
        check["deviceId"] = MQTT_DEVICE_ID;
        check["recordTime"] = timestamp;
        // Report only what this firmware can actually inspect. Missing drivers
        // are not physical failures; GPIO output init is not optical proof.
        check["tempHumiditySensor"] = "NOT_CONFIGURED";
        check["heartRateSpo2Sensor"] = "NOT_CONFIGURED";
        check["batteryModule"] = "NOT_CONFIGURED";
        check["compass"] = "NOT_CONFIGURED";
        check["camera"] = "EXTERNAL";
        check["gps"] = ct511n_last_gps(&lat, &lon) ? "OK" : "WAITING";
        check["gyroscope"] = mpu6050IsReady() ? "OK" : "FAIL";
        check["lightSensor"] = lightSensorIsReady() ? "OK" : "FAIL";
        check["warningLight"] = signalStripDriverReady() ? "READY" : "FAIL";
        String body, response; serializeJson(check, body);
        auto budget = platformIoBudget(6000, 3000);
        ScopedEdgeMediaPause exclusive;
        int status = -1;
        reported = exclusive.acquired() && postRelayJson("/api/sheb", body, response, status, &budget) && status == 201;
        Serial.printf("[self-check] status=%d reported=%d; no sensor readings fabricated\n", status, reported);
      }
    }
    vTaskDelay(pdMS_TO_TICKS(1000));
  }
}
}
void initDeviceReporting() {
  if (xTaskCreate(reportingTask, "device_report", 12288, nullptr, 1, nullptr) != pdPASS)
    Serial.println("[self-check] reporting task could not start");
}
