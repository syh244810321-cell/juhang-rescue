#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// Initializes the on-device Chinese TTS (esp_tts_chinese, 小乐 voice). Call
// once from the wake task before any offline voice feedback is needed.
bool initLocalTts(void);

// Speaks a short Chinese phrase through the speaker entirely on-device (no
// network). Blocks until the phrase finishes.
bool speakLocal(const char* chinese);

#ifdef __cplusplus
}
#endif
