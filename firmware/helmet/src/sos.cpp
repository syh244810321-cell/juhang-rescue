#include <Arduino.h>

#include "config.h"
#include "sos.h"

namespace {
unsigned long pressedSinceMs = 0;
bool reported = false;
}  // namespace

void initSosButton() {
  pinMode(PIN_SOS_BUTTON, INPUT_PULLUP);
}

// How long the SOS button has been held (ms), 0 when not pressed. Shared by the
// trigger (3 s -> SOS) and the cancel (2 s while SOS is active) logic.
unsigned long sosButtonHeldMs() {
  const bool pressed = digitalRead(PIN_SOS_BUTTON) == LOW;
  if (!pressed) {
    pressedSinceMs = 0;
    reported = false;
    return 0;
  }
  if (pressedSinceMs == 0) pressedSinceMs = millis();
  return millis() - pressedSinceMs;
}

bool readSosTriggered() {
  const unsigned long held = sosButtonHeldMs();
  if (held == 0) {
    reported = false;
    return false;
  }
  if (!reported && held >= SOS_HOLD_MS) {
    reported = true;
    return true;
  }
  return false;
}

