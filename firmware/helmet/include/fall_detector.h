#pragma once

#include <stdbool.h>

// Fall detector. Owns the MPU6050 after initMpu6050() and runs a dedicated
// 50 Hz task so TTS playback in the main loop can never starve it. It is the
// ONLY trigger: the 3-stage machine (free fall -> impact -> sustained tilt)
// confirms a fall and raises consume_pending() for the voice wake task, which
// runs the wearer confirmation flow (报告 via MQTT, or "安全" cancels).
// There is deliberately no standalone collision trigger.
// All Wire1/I2C access happens inside this task; the main loop must not read
// the MPU6050 bus directly.

bool fall_detector_init(void);

// Returns true once per confirmed fall. Consumed by the voice wake task to
// start the voice confirmation window.
bool fall_detector_consume_pending(void);

// Test hook for serial command 'f': simulates a confirmed fall so the voice
// confirmation flow can be exercised on the bench without dropping the helmet.
// The confirmation still runs on the voice wake task (proper microphone
// access), not on the caller's task.
void fall_detector_trigger_pending(void);

// Telemetry accessors (used by serial debug and, later, the teammate's screen).
float fall_detector_tilt_deg(void);
const char* fall_detector_state_name(void);
