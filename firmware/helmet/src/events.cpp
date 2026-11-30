#include <Arduino.h>

#include "events.h"

const char* eventName(RescueEvent event) {
  switch (event) {
    case RescueEvent::ObstacleNear: return "obstacle_near";
    case RescueEvent::HeadAbnormal: return "head_abnormal";
    case RescueEvent::Sos: return "sos";
    default: return "normal";
  }
}

const char* eventLevel(RescueEvent event) {
  switch (event) {
    case RescueEvent::ObstacleNear: return "medium";
    case RescueEvent::HeadAbnormal: return "high";
    case RescueEvent::Sos: return "critical";
    default: return "low";
  }
}

void publishEvent(RescueEvent event) {
  // The same JSON shape will later be posted to the shared helmet/vest dashboard.
  Serial.printf(
      "{\"device_id\":\"helmet_01\",\"event\":\"%s\",\"level\":\"%s\",\"timestamp_ms\":%lu}\n",
      eventName(event), eventLevel(event), millis());
}

