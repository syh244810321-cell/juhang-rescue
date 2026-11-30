#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// Headlamp control for the voice module. The MOS pin is owned by the main
// firmware (headlamp.cpp / initHeadlamp); these wrappers map spoken commands
// onto it without disturbing the Auto/Force mode state machine.
void helmet_actions_init(void);
void helmet_actions_set_headlamp(bool enabled);
bool helmet_actions_headlamp_is_on(void);

// The outward-facing rescue strip has two user-visible states: amber warning
// and red emergency. The emergency state has priority over routine commands.
void helmet_actions_set_warning_light(bool enabled);
void helmet_actions_set_emergency_light(bool enabled);

#ifdef __cplusplus
}
#endif
