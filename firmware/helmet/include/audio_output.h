#pragma once

#include <Arduino.h>
#include "bounded_http_io.h"

// Initializes the MAX98357A I2S output. Call once from setup().
bool initAudioOutput();

// A short, non-continuous tone used only to verify speaker wiring.
void playAudioTestTone();

// Two brief high tones that tell the wearer the microphone is now recording.
void playAudioRecordStartCue();

// Plays the same wiring test tone at 24 kHz, matching cloud TTS WAV output.
void playAudio24kTestTone();

// Downloads a standard mono 16-bit WAV over HTTP and streams it to MAX98357A.
// Intended for short cloud TTS replies only.
bool playWavFromHttpUrl(const String& url, bounded_http::Budget* budget = nullptr);

// Writes PCM16 audio to the shared MAX98357A I2S stream, serialized by an
// internal mutex so broadcast playback, cloud TTS and cue tones never
// interleave. Blocks until the chunk is accepted by the DMA.
bool speakerWriteRaw(const void* data, size_t bytes);
