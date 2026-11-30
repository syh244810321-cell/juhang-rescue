#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "model_path.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    OFFLINE_INTENT_NONE = 0,
    OFFLINE_INTENT_WAKE,          // "炬航助手" / "你好炬航助手" (used as the wake phrase)
    OFFLINE_INTENT_HEADLAMP_ON,
    OFFLINE_INTENT_HEADLAMP_OFF,
    OFFLINE_INTENT_WARNING_LIGHT_ON,
    OFFLINE_INTENT_WARNING_LIGHT_OFF,
    OFFLINE_INTENT_BROADCAST_START,
    OFFLINE_INTENT_BROADCAST_STOP,
    OFFLINE_INTENT_BROADCAST_RECORD,
    OFFLINE_INTENT_BROADCAST_CLEAR,
    // A reversible work scene: it turns on the headlamp and amber warning
    // strip together. It never starts, stops, or changes the custom broadcast.
    OFFLINE_INTENT_NIGHT_WORK_ON,
    OFFLINE_INTENT_NIGHT_WORK_OFF,
    OFFLINE_INTENT_DISTRESS_REQUEST,
    OFFLINE_INTENT_DISTRESS_CONFIRM,
    // Wearer says one of these inside the fall-confirmation window to abort a
    // fall report ("安全"/"我没事"/"取消"). Anything else — including silence
    // (timeout) — reports, because an injured wearer cannot answer.
    OFFLINE_INTENT_FALL_SAFE,
    OFFLINE_INTENT_DEVICE_STATUS,
} offline_intent_t;

bool offline_commands_init(srmodel_list_t *models);
const char *offline_commands_name(offline_intent_t intent);
bool offline_commands_is_ready(void);
int offline_commands_frame_size(void);

// Incremental raw-command detection. MultiNet accepts plain 16 kHz / 16-bit
// frames, so this path has no internal ring buffer and cannot deadlock when
// driven from inside a cloud recording. Call begin() once, then feed() each
// microphone chunk; feed() returns an intent as soon as a command (or the
// wake phrase) is recognized.
bool offline_commands_raw_begin(void);
offline_intent_t offline_commands_detect_raw(int16_t *pcm, size_t samples);

// Standalone fixed-command listening window for the offline mode. Reads the
// microphone for a short window and returns the first recognized intent.
offline_intent_t offline_commands_listen_raw(void);
offline_intent_t offline_commands_listen_raw_ms(uint32_t ms);

// Matches a cloud ASR transcript against the fixed command phrases. The cloud
// speech recognizer is far more reliable than on-device MultiNet, so online
// fixed commands are detected from the transcript instead of raw audio.
offline_intent_t offline_commands_match_transcript(const char *transcript);

#ifdef __cplusplus
}
#endif
