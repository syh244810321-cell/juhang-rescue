#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// Starts the always-on wake word detection task. Called once from setup().
// The task loads the esp-sr models, initializes the voice modules, then feeds
// the microphone to MultiNet in a loop; a "炬航助手" detection routes into
// voice_controller_handle_wake().
void initVoiceSystem(void);

#ifdef __cplusplus
}
#endif
