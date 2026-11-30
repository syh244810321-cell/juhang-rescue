#include <Arduino.h>

#include "config.h"
#include "headlamp.h"

namespace {
HeadlampMode mode = HeadlampMode::Auto;
bool lampOn = false;

void applyLamp(bool shouldTurnOn) {
  if (lampOn == shouldTurnOn) return;

  lampOn = shouldTurnOn;
  digitalWrite(PIN_HEADLAMP_MOS, lampOn ? HIGH : LOW);
  Serial.printf("{\"device_id\":\"helmet_01\",\"actuator\":\"headlamp\",\"state\":\"%s\"}\n", lampOn ? "on" : "off");
}
}  // namespace

void initHeadlamp() {
  pinMode(PIN_HEADLAMP_MOS, OUTPUT);
  digitalWrite(PIN_HEADLAMP_MOS, LOW);
  Serial.println("Headlamp MOS output ready on GPIO7.");
}

void updateHeadlamp(bool environmentIsDark) {
  switch (mode) {
    case HeadlampMode::ForceOn:
      applyLamp(true);
      break;
    case HeadlampMode::ForceOff:
      applyLamp(false);
      break;
    case HeadlampMode::Auto:
      applyLamp(environmentIsDark);
      break;
  }
}

void setHeadlampMode(HeadlampMode newMode) {
  mode = newMode;
  const char* name = mode == HeadlampMode::Auto ? "auto" : mode == HeadlampMode::ForceOn ? "force_on" : "force_off";
  Serial.printf("{\"device_id\":\"helmet_01\",\"actuator\":\"headlamp\",\"mode\":\"%s\"}\n", name);
}

HeadlampMode getHeadlampMode() { return mode; }

bool isHeadlampOn() {
  return lampOn;
}

void setHeadlampRaw(bool on) {
  applyLamp(on);
}
