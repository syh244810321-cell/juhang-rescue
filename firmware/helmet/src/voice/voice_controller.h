#pragma once

#include <stdbool.h>

#include "offline_commands.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    VOICE_STATE_IDLE,
    VOICE_STATE_COMMAND_LISTEN,
    VOICE_STATE_CLOUD_TURN,
    VOICE_STATE_BROADCAST_RECORDING,
    VOICE_STATE_BROADCASTING,
    VOICE_STATE_SELF_DISTRESS_CONFIRM,
    VOICE_STATE_FALL_CONFIRM,
} voice_state_t;

// The central voice state owner. Offline commands, broadcast capture, and
// safety confirmations enter through this module instead of the app loop.
void voice_controller_init(void);
void voice_controller_handle_wake(void);

// Fall confirmation, driven by the voice wake task's normal detection loop
// (NOT a blocking listen — a blocking listen starves the microphone during
// the prompt and misses the wearer's "安全"). The wake task calls begin() when
// fall_detector_consume_pending() fires, then feeds the detected intent into
// poll_fall_confirm() each loop tick:
//   - "安全/取消/我没事"   -> cancel (clear the emergency light, no report)
//   - "需要帮助/救命/求援" -> report (red light + MQTT SOS source=fall)
//   - 8 s timeout          -> report (unresponsive wearer is the worst case)
// poll_fall_confirm() returns true when the window is done so the wake task
// can resume normal wake listening.
void voice_controller_begin_fall_confirm(void);
bool voice_controller_fall_confirm_active(void);
// True once the prompt has finished playing and the countdown is running. The
// wake task must only feed the microphone to MultiNet while this is true —
// otherwise the prompt itself (which says "安全"/"需要帮助") is heard by the
// mic and the helmet cancels/reports its own prompt.
bool voice_controller_fall_confirm_armed(void);
bool voice_controller_poll_fall_confirm(offline_intent_t intent);
// True once after a fall was reported, so the main loop can publish the MQTT
// SOS(source=fall) event. Publishing is deferred to the main loop because
// PubSubClient is not thread-safe and the confirmation runs on the wake task.
bool voice_controller_consume_fall_report(void);
voice_state_t voice_controller_get_state(void);
bool voice_controller_can_wake_listen(void);

#ifdef __cplusplus
}
#endif
