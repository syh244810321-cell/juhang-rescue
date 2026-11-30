#pragma once

#include <Arduino.h>

#include "voice/offline_commands.h"

// Initializes the INMP441 I2S input. It is safe to initialize before the
// microphone is connected; data remains near zero until the hardware is wired.
bool initMicrophone();

// Turns serial microphone-level output on or off for wiring verification.
void toggleMicrophoneTelemetry();

// Reads a short sample block and publishes a simple level value when enabled.
void updateMicrophone();

// Records a short 16 kHz mono WAV and returns a Base64 payload for the local
// relay. The duration is bounded to keep ESP32 heap use predictable.
// When silenceEndMs > 0 the capture stops early after that many milliseconds of
// trailing silence once speech has been detected (voice-activity gate); passing
// 0 keeps the fixed-length recording.
bool captureMicrophoneWavBase64(String& audioBase64,
                                unsigned long durationMs = 3000,
                                unsigned long silenceEndMs = 0);

// Like captureMicrophoneWavBase64, but ALSO feeds the same audio to the local
// offline-command recognizer (MultiNet, unclipped >>16 samples) during the
// recording. When a fixed command is recognized, *outIntent is set, the
// recording stops early and audioBase64 is left empty — the caller then
// executes the command locally instead of uploading to the cloud, so online
// fixed commands respond as fast as offline ones.
bool captureMicrophoneWavBase64WithIntent(String& audioBase64,
                                          unsigned long durationMs,
                                          offline_intent_t* outIntent);

// Reads raw 32-bit I2S frames from the shared INMP441 stream, serialized by an
// internal mutex so the voice wake task, telemetry and one-shot captures never
// interleave on the DMA. Returns false if the lock or the I2S read times out.
bool micReadRawSamples(int32_t* buffer, size_t sampleCount, size_t* bytesRead,
                       uint32_t timeoutMs = 250);
