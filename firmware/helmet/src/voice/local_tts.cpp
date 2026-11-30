// Offline spoken feedback from pre-generated clips (voice_clips.cpp). The old
// esp_tts_chinese (小乐) path was disabled because the 4.5 MB compiled-in voice
// cannot fit the 3 MB app partition and its init panicked. Instead, the fixed
// feedback vocabulary is synthesized once by scripts/gen_voice_clips.py (via
// the local relay TTS), stored as 8-bit mu-law, and played back here.
#include "local_tts.h"

#include <Arduino.h>

#include "audio_output.h"
#include "voice_clips.h"

bool initLocalTts(void) {
  // No TTS engine; clips are pre-generated. Kept as a no-op for API compat.
  return true;
}

bool speakLocal(const char* chinese) {
  const VoiceClip* clip = find_voice_clip(chinese);
  if (clip == 0) {
    clip = find_extra_voice_clip(chinese);
  }
  if (clip == 0 || clip->bytes == 0) {
    Serial.printf("[local_tts] no offline clip for '%s'\n",
                  chinese != 0 ? chinese : "(null)");
    return false;
  }

  // Decode 8-bit mu-law through the lookup table and stream to the speaker in
  // 128-sample chunks (same chunking as the tone player).
  int16_t out[128];
  uint32_t pos = 0;
  while (pos < clip->bytes) {
    size_t n = 0;
    while (n < 128 && pos < clip->bytes) {
      out[n++] = kUlawTable[clip->ulaw[pos++]];
    }
    if (n > 0 && !speakerWriteRaw(out, n * sizeof(int16_t))) return false;
  }
  return true;
}
