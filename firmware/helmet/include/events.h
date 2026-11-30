#pragma once

enum class RescueEvent {
  Normal,
  ObstacleNear,
  HeadAbnormal,
  Sos,
};

const char* eventName(RescueEvent event);
const char* eventLevel(RescueEvent event);
void publishEvent(RescueEvent event);

