#include "microphone.h"

#include <Arduino.h>
#include <driver/i2s.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <math.h>

#include "config.h"

namespace {
constexpr uint32_t kSampleRate = 16000;
constexpr size_t kSampleCount = 128;
constexpr size_t kCaptureReadSamples = 256;
// Voice-activity gate threshold: a chunk whose RMS (after >>14, 16-bit) is at
// or above this counts as speech. Calibrated 2026-08-03 from live data: speech
// RMS ~18500, ambient-noise RMS 778-4002, so 8000 cleanly separates the two.
// Tune up if background noise keeps captures running long, down if soft speech
// gets cut off.
constexpr int32_t kSilenceRmsThreshold = 8000;
constexpr unsigned long kTelemetryIntervalMs = 500;

bool microphoneReady = false;
bool telemetryEnabled = false;
unsigned long lastTelemetryMs = 0;
SemaphoreHandle_t micLock = nullptr;

void writeLe16(uint8_t* bytes, uint16_t value) {
  bytes[0] = static_cast<uint8_t>(value & 0xff);
  bytes[1] = static_cast<uint8_t>((value >> 8) & 0xff);
}

void writeLe32(uint8_t* bytes, uint32_t value) {
  bytes[0] = static_cast<uint8_t>(value & 0xff);
  bytes[1] = static_cast<uint8_t>((value >> 8) & 0xff);
  bytes[2] = static_cast<uint8_t>((value >> 16) & 0xff);
  bytes[3] = static_cast<uint8_t>((value >> 24) & 0xff);
}

String base64Encode(const uint8_t* data, size_t length) {
  static constexpr char kAlphabet[] =
      "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  String encoded;
  encoded.reserve(((length + 2) / 3) * 4);

  for (size_t index = 0; index < length; index += 3) {
    const uint32_t first = data[index];
    const uint32_t second = index + 1 < length ? data[index + 1] : 0;
    const uint32_t third = index + 2 < length ? data[index + 2] : 0;
    const uint32_t group = (first << 16) | (second << 8) | third;
    encoded += kAlphabet[(group >> 18) & 0x3f];
    encoded += kAlphabet[(group >> 12) & 0x3f];
    encoded += index + 1 < length ? kAlphabet[(group >> 6) & 0x3f] : '=';
    encoded += index + 2 < length ? kAlphabet[group & 0x3f] : '=';
  }
  return encoded;
}
}  // namespace

bool initMicrophone() {
  const i2s_config_t i2sConfig = {
      .mode = static_cast<i2s_mode_t>(I2S_MODE_MASTER | I2S_MODE_RX),
      .sample_rate = kSampleRate,
      .bits_per_sample = I2S_BITS_PER_SAMPLE_32BIT,
      // INMP441 selects its left output channel when its L/R pin is grounded.
      .channel_format = I2S_CHANNEL_FMT_ONLY_LEFT,
      .communication_format = I2S_COMM_FORMAT_I2S,
      .intr_alloc_flags = 0,
      .dma_buf_count = 8,
      .dma_buf_len = 64,
      .use_apll = false,
      .tx_desc_auto_clear = false,
      .fixed_mclk = 0,
  };

  const i2s_pin_config_t pinConfig = {
      .bck_io_num = PIN_MIC_BCLK,
      .ws_io_num = PIN_MIC_WS,
      .data_out_num = I2S_PIN_NO_CHANGE,
      .data_in_num = PIN_MIC_SD,
  };

  if (i2s_driver_install(I2S_NUM_1, &i2sConfig, 0, nullptr) != ESP_OK ||
      i2s_set_pin(I2S_NUM_1, &pinConfig) != ESP_OK) {
    Serial.println("INMP441 init failed: I2S configuration error.");
    return false;
  }

  micLock = xSemaphoreCreateMutex();
  microphoneReady = true;
  Serial.println("INMP441 ready. Send m to toggle microphone level telemetry.");
  return true;
}

void toggleMicrophoneTelemetry() {
  if (!microphoneReady) {
    Serial.println("INMP441 is not ready.");
    return;
  }

  telemetryEnabled = !telemetryEnabled;
  Serial.printf("INMP441 telemetry: %s\n", telemetryEnabled ? "on" : "off");
}

void updateMicrophone() {
  if (!microphoneReady || !telemetryEnabled ||
      millis() - lastTelemetryMs < kTelemetryIntervalMs) {
    return;
  }
  lastTelemetryMs = millis();

  int32_t rawSamples[kSampleCount];
  size_t bytesRead = 0;
  // The wake task yields once between frames. Give telemetry a short chance
  // to observe the shared I2S stream; this runs only twice per second and is
  // strictly diagnostic, so it cannot noticeably interrupt wake detection.
  if (!micReadRawSamples(rawSamples, kSampleCount, &bytesRead, 20) ||
      bytesRead == 0) {
    return;
  }

  const size_t count = bytesRead / sizeof(int32_t);
  int64_t squareSum = 0;
  int32_t peak = 0;
  for (size_t index = 0; index < count; ++index) {
    // INMP441 sends 24-bit samples left-aligned in a 32-bit I2S frame.
    const int32_t sample = rawSamples[index] >> 14;
    const int32_t magnitude = abs(sample);
    peak = max(peak, magnitude);
    squareSum += static_cast<int64_t>(sample) * sample;
  }

  const float rms = sqrtf(static_cast<float>(squareSum) / count);
  Serial.printf("{\"device_id\":\"helmet_01\",\"sensor\":\"microphone\",\"rms\":%.0f,\"peak\":%ld}\n",
                rms, static_cast<long>(peak));
}

static bool captureWavInternal(String& audioBase64, unsigned long durationMs,
                               unsigned long silenceEndMs,
                               offline_intent_t* outIntent) {
  if (!microphoneReady) {
    Serial.println("Voice capture failed: INMP441 is not ready.");
    return false;
  }

  durationMs = constrain(durationMs, 800UL, 3000UL);
  const size_t pcmSamples = static_cast<size_t>(kSampleRate) * durationMs / 1000;
  const size_t pcmBytes = pcmSamples * sizeof(int16_t);
  const size_t wavBytes = 44 + pcmBytes;
  auto* wav = static_cast<uint8_t*>(malloc(wavBytes));
  if (!wav) {
    Serial.println("Voice capture failed: not enough memory.");
    return false;
  }

  memcpy(wav, "RIFF", 4);
  writeLe32(wav + 4, static_cast<uint32_t>(wavBytes - 8));
  memcpy(wav + 8, "WAVEfmt ", 8);
  writeLe32(wav + 16, 16);
  writeLe16(wav + 20, 1);
  writeLe16(wav + 22, 1);
  writeLe32(wav + 24, kSampleRate);
  writeLe32(wav + 28, kSampleRate * sizeof(int16_t));
  writeLe16(wav + 32, sizeof(int16_t));
  writeLe16(wav + 34, 16);
  memcpy(wav + 36, "data", 4);
  writeLe32(wav + 40, static_cast<uint32_t>(pcmBytes));

  const bool wasTelemetryEnabled = telemetryEnabled;
  telemetryEnabled = false;
  // Optional: feed the SAME audio to the local command recognizer (MultiNet)
  // with unclipped >>16 samples. A fixed command detected here lets the caller
  // execute instantly without the cloud round-trip, so online fixed commands
  // respond as fast as offline ones. Falls back to plain capture if MultiNet
  // is not ready.
  bool feedCommands = (outIntent != nullptr);
  if (feedCommands && !offline_commands_raw_begin()) feedCommands = false;
  int16_t pcm16[kCaptureReadSamples];
  int32_t rawSamples[kCaptureReadSamples];
  size_t captured = 0;
  // Voice-activity gate: end early after silenceEndMs of trailing silence, but
  // only once a speech burst has been heard so the capture never stops before
  // the user starts talking. RMS is computed on the same >>14 samples written
  // to the WAV.
  bool speechDetected = false;
  bool vadStoppedEarly = false;
  unsigned long trailingSilenceMs = 0;
  int32_t maxRmsSeen = 0;
  double finalRms = 0.0;
  const unsigned long chunkMs = kCaptureReadSamples * 1000UL / kSampleRate;
  const unsigned long captureStarted = millis();
  while (captured < pcmSamples) {
    if (millis() - captureStarted >= durationMs + 1500UL) {
      telemetryEnabled = wasTelemetryEnabled;
      free(wav);
      Serial.println("Voice capture failed: wall-clock deadline exceeded.");
      return false;
    }
    size_t bytesRead = 0;
    if (!micReadRawSamples(rawSamples, kCaptureReadSamples, &bytesRead, 250) ||
        bytesRead == 0) {
      telemetryEnabled = wasTelemetryEnabled;
      free(wav);
      Serial.println("Voice capture failed: microphone read error.");
      return false;
    }

    const size_t count = min(bytesRead / sizeof(int32_t), pcmSamples - captured);
    int64_t squareSum = 0;
    for (size_t index = 0; index < count; ++index) {
      if (feedCommands) pcm16[index] = static_cast<int16_t>(rawSamples[index] >> 16);
      const int16_t sample = static_cast<int16_t>(rawSamples[index] >> 14);
      squareSum += static_cast<int32_t>(sample) * sample;
      wav[44 + (captured + index) * 2] = static_cast<uint8_t>(sample & 0xff);
      wav[45 + (captured + index) * 2] =
          static_cast<uint8_t>((static_cast<uint16_t>(sample) >> 8) & 0xff);
    }
    captured += count;

    if (feedCommands) {
      const offline_intent_t intent = offline_commands_detect_raw(pcm16, count);
      if (intent != OFFLINE_INTENT_NONE) {
        // Command recognized; the WAV is discarded and the caller executes it
        // locally (no cloud upload).
        *outIntent = intent;
        telemetryEnabled = wasTelemetryEnabled;
        free(wav);
        audioBase64 = "";
        return true;
      }
    }

    if (silenceEndMs > 0) {
      finalRms = sqrt(static_cast<double>(squareSum) / static_cast<double>(count));
      if (finalRms >= kSilenceRmsThreshold) {
        speechDetected = true;
        trailingSilenceMs = 0;
      } else if (speechDetected) {
        trailingSilenceMs += chunkMs;
        if (trailingSilenceMs >= silenceEndMs) {
          vadStoppedEarly = true;
          break;
        }
      }
      if (finalRms > maxRmsSeen) maxRmsSeen = static_cast<int32_t>(finalRms);
    }
  }
  if (silenceEndMs > 0) {
    Serial.printf("[VAD] speech=%d earlyStop=%d maxRms=%d finalRms=%d "
                  "trailingMs=%lu threshold=%d\n",
                  (int)speechDetected, (int)vadStoppedEarly, maxRmsSeen,
                  (int)finalRms, (unsigned long)trailingSilenceMs,
                  (int)kSilenceRmsThreshold);
  }
  telemetryEnabled = wasTelemetryEnabled;

  // The voice gate may have stopped early; rewind the WAV headers to the actual
  // captured sample count so the tail is not uninitialized heap bytes.
  const size_t actualPcmBytes = captured * sizeof(int16_t);
  const size_t actualWavBytes = 44 + actualPcmBytes;
  writeLe32(wav + 4, static_cast<uint32_t>(actualWavBytes - 8));
  writeLe32(wav + 40, static_cast<uint32_t>(actualPcmBytes));

  audioBase64 = base64Encode(wav, actualWavBytes);
  free(wav);
  if (!audioBase64.length()) {
    Serial.println("Voice capture failed: audio encoding error.");
    return false;
  }
  const unsigned long capturedMs =
      actualPcmBytes / sizeof(int16_t) * 1000UL / kSampleRate;
  Serial.printf("Voice capture complete: %u ms, %u WAV bytes.\n",
                static_cast<unsigned>(capturedMs),
                static_cast<unsigned>(actualWavBytes));
  return true;
}

bool captureMicrophoneWavBase64(String& audioBase64, unsigned long durationMs,
                                unsigned long silenceEndMs) {
  return captureWavInternal(audioBase64, durationMs, silenceEndMs, nullptr);
}

bool captureMicrophoneWavBase64WithIntent(String& audioBase64,
                                          unsigned long durationMs,
                                          offline_intent_t* outIntent) {
  if (outIntent != nullptr) *outIntent = OFFLINE_INTENT_NONE;
  return captureWavInternal(audioBase64, durationMs, 0, outIntent);
}

bool micReadRawSamples(int32_t* buffer, size_t sampleCount, size_t* bytesRead,
                       uint32_t timeoutMs) {
  if (!microphoneReady || !micLock) return false;
  if (!xSemaphoreTake(micLock, pdMS_TO_TICKS(timeoutMs))) return false;
  const esp_err_t status =
      i2s_read(I2S_NUM_1, buffer, sampleCount * sizeof(int32_t), bytesRead,
               pdMS_TO_TICKS(min<uint32_t>(timeoutMs, 250)));
  xSemaphoreGive(micLock);
  return status == ESP_OK;
}
