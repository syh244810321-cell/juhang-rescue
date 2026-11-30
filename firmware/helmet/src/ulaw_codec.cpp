#include "ulaw_codec.h"

namespace {

// G.711 mu-law segment boundaries. Mirrors the verified backend algorithm
// (UlawCodec.java) so encode/decode stay interoperable end to end.
constexpr int16_t kSegEnd[8] = {0xFF, 0x1FF, 0x3FF, 0x7FF,
                                0xFFF, 0x1FFF, 0x3FFF, 0x7FFF};

}  // namespace

uint8_t ulaw_encode_sample(int16_t pcm) {
  const int sign = pcm < 0 ? 0x80 : 0;
  int sample = pcm < 0 ? -pcm : pcm;
  if (sample > 32635) sample = 32635;   // 0x7FFF - BIAS
  sample += 0x84;                        // BIAS = 132
  int seg = 0;
  while (sample > kSegEnd[seg]) ++seg;
  const int mantissa = (sample >> (seg + 3)) & 0x0F;
  return static_cast<uint8_t>(~(sign | (seg << 4) | mantissa));
}

size_t ulaw_encode_pcm16(const int16_t* pcm, size_t sampleCount, uint8_t* out) {
  for (size_t i = 0; i < sampleCount; ++i) {
    out[i] = ulaw_encode_sample(pcm[i]);
  }
  return sampleCount;
}
