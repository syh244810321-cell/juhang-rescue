#pragma once

#include <stdint.h>
#include <stddef.h>

// G.711 mu-law encoding for the 4G voice path. The firmware compresses the
// recorded PCM16 audio to 8-bit mu-law before uploading (halving the bytes over
// the slow 230400-bps UART), and the Spring Boot backend decodes it back before
// ASR. The algorithm here is the exact inverse of the backend's UlawCodec and
// the firmware's own kUlawTable (voice_clips.cpp) — verified byte-for-byte.
//
// Decoding is not provided here: the existing kUlawTable lookup already covers
// it (see voice_clips.h).

#ifdef __cplusplus
extern "C" {
#endif

// Encodes one signed 16-bit PCM sample to a mu-law byte.
uint8_t ulaw_encode_sample(int16_t pcm);

// Encodes a PCM16 buffer (little-endian) in place to mu-law bytes. Writes
// exactly srcBytes/2 bytes to out. Returns the number of mu-law bytes written.
size_t ulaw_encode_pcm16(const int16_t* pcm, size_t sampleCount, uint8_t* out);

#ifdef __cplusplus
}
#endif
