#pragma once

#include <stdbool.h>

#include "offline_commands.h"

#ifdef __cplusplus
extern "C" {
#endif

// Records one question while simultaneously checking the same audio for an
// offline fixed command. When a command is recognized it is returned in
// *out_intent and the recording is discarded. Otherwise the recording is
// sent through the local relay for ASR, Qwen, TTS and WAV playback. Returns
// true when either an offline command was recognized or the cloud answer
// finished playing.
bool start_cloud_voice_turn(offline_intent_t *out_intent);

bool is_voice_network_ready(void);

// Speaks a short Chinese phrase through the local relay /api/tts and the
// speaker. Returns true only when the audio has finished playing.
bool speak_text_via_cloud(const char *text);

// Short feedback tones owned by the speaker. Kept here so offline command
// routing can confirm actions without depending on the cloud.
void play_wake_cue(void);
void play_headlamp_on_cue(void);
void play_headlamp_off_cue(void);
void play_pending_module_cue(void);
void play_status_offline_cue(void);
void play_cloud_failure_cue(void);
void play_broadcast_record_cue(void);
void play_broadcast_saved_cue(void);
void play_distress_alarm(void);

#ifdef __cplusplus
}
#endif
