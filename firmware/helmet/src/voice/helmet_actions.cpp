#include "helmet_actions.h"

#include "headlamp.h"
#include "signal_strip.h"

extern "C" {

void helmet_actions_init(void) {
  // The headlamp MOS is already configured by initHeadlamp() in setup().
}

void helmet_actions_set_headlamp(bool enabled) {
  if (enabled) {
    // Spoken "打开头灯": keep it on regardless of ambient light.
    setHeadlampMode(HeadlampMode::ForceOn);
  } else {
    // Spoken "关闭头灯": turn it off NOW but restore Auto so the light sensor
    // keeps working. A ForceOff lamp would never auto-open at dusk (bug fixed).
    setHeadlampRaw(false);
    setHeadlampMode(HeadlampMode::Auto);
  }
}

bool helmet_actions_headlamp_is_on(void) {
  return isHeadlampOn();
}

void helmet_actions_set_warning_light(bool enabled) {
  setSignalStripWarning(enabled);
}

void helmet_actions_set_emergency_light(bool enabled) {
  setSignalStripEmergency(enabled);
}

}  // extern "C"
