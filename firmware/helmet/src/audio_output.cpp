#include "audio_output.h"

#include <Arduino.h>
#include <HTTPClient.h>
#include <WiFiClient.h>
#include <driver/i2s.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <math.h>

#include "cloud_secrets.h"
#include "config.h"
#include "platform_http.h"
#include "voice_clips.h"

namespace {
constexpr uint32_t kSampleRate = 16000;
constexpr uint32_t kToneHz = 880;
constexpr uint32_t kToneDurationMs = 700;
constexpr size_t kBufferSamples = 256;
constexpr int16_t kToneAmplitude = 4200;

bool audioReady = false;
SemaphoreHandle_t speakerLock = nullptr;

uint16_t readLe16(const uint8_t* bytes) {
  return static_cast<uint16_t>(bytes[0]) |
         (static_cast<uint16_t>(bytes[1]) << 8);
}

uint32_t readLe32(const uint8_t* bytes) {
  return static_cast<uint32_t>(bytes[0]) |
         (static_cast<uint32_t>(bytes[1]) << 8) |
         (static_cast<uint32_t>(bytes[2]) << 16) |
         (static_cast<uint32_t>(bytes[3]) << 24);
}

void playTone(uint32_t sampleRate, uint32_t toneHz, uint32_t durationMs) {
  if (!audioReady) {
    Serial.println("MAX98357A is not ready.");
    return;
  }

  // The ESP32-S3/MAX98357A path is stable only when the I2S clock stays at
  // the value configured during driver installation. Re-applying even 16 kHz
  // can mute this board, so unsupported diagnostic rates are not switched.
  if (sampleRate != kSampleRate) {
    Serial.println("Audio rate switch skipped; output stays at 16kHz.");
    return;
  }
  int16_t samples[kBufferSamples];
  const uint32_t totalSamples = sampleRate * durationMs / 1000;

  for (uint32_t offset = 0; offset < totalSamples; offset += kBufferSamples) {
    const size_t count = min<uint32_t>(kBufferSamples, totalSamples - offset);
    for (size_t index = 0; index < count; ++index) {
      const float phase = 2.0f * PI * toneHz * (offset + index) / sampleRate;
      samples[index] = static_cast<int16_t>(sinf(phase) * kToneAmplitude);
    }

    if (!speakerWriteRaw(samples, count * sizeof(int16_t))) break;
  }

  i2s_zero_dma_buffer(I2S_NUM_0);
}
}  // namespace

bool initAudioOutput() {
  const i2s_config_t i2sConfig = {
      .mode = static_cast<i2s_mode_t>(I2S_MODE_MASTER | I2S_MODE_TX),
      .sample_rate = kSampleRate,
      .bits_per_sample = I2S_BITS_PER_SAMPLE_16BIT,
      .channel_format = I2S_CHANNEL_FMT_ONLY_LEFT,
      .communication_format = I2S_COMM_FORMAT_STAND_I2S,
      .intr_alloc_flags = 0,
      .dma_buf_count = 8,
      .dma_buf_len = 64,
      .use_apll = false,
      .tx_desc_auto_clear = true,
      .fixed_mclk = 0,
  };

  const i2s_pin_config_t pinConfig = {
      .bck_io_num = PIN_AUDIO_BCLK,
      .ws_io_num = PIN_AUDIO_LRC,
      .data_out_num = PIN_AUDIO_DIN,
      .data_in_num = I2S_PIN_NO_CHANGE,
  };

  if (i2s_driver_install(I2S_NUM_0, &i2sConfig, 0, nullptr) != ESP_OK ||
      i2s_set_pin(I2S_NUM_0, &pinConfig) != ESP_OK) {
    Serial.println("MAX98357A init failed: I2S configuration error.");
    return false;
  }

  speakerLock = xSemaphoreCreateMutex();
  audioReady = true;
  Serial.println("MAX98357A ready. Send p for a short speaker test tone.");
  return true;
}

bool speakerWriteRaw(const void* data, size_t bytes) {
  if (!audioReady || !speakerLock) return false;
  if (!xSemaphoreTake(speakerLock, pdMS_TO_TICKS(2000))) return false;
  size_t written = 0;
  const esp_err_t status =
      i2s_write(I2S_NUM_0, data, bytes, &written, pdMS_TO_TICKS(500));
  xSemaphoreGive(speakerLock);
  return status == ESP_OK && written == bytes;
}

void playAudioTestTone() {
  playTone(kSampleRate, kToneHz, kToneDurationMs);
  Serial.println("Speaker test tone played.");
}

void playAudioRecordStartCue() {
  playTone(kSampleRate, 1046, 85);
  delay(80);
  playTone(kSampleRate, 1319, 110);
}

void playAudio24kTestTone() {
  Serial.println("24kHz direct speaker test is disabled; use p for 16kHz output.");
}

bool playWavFromHttpUrl(const String& url, bounded_http::Budget* sharedBudget) {
  if (!audioReady) {
    Serial.println("WAV playback failed: MAX98357A is not ready.");
    return false;
  }

  // The backend returns TTS as a RELATIVE /tts-out/<uuid>.wav path (resolved by
  // the helmet against its own relay base so the same clip works over WiFi or
  // the public tunnel). Resolve it here before opening the HTTP client.
  String fullUrl = url;
  if (url.startsWith("/")) {
    fullUrl = String(CLOUD_RELAY_URL) + url;
  }
  PlatformEndpoint endpoint;
  if (!parsePlatformEndpoint(fullUrl, endpoint)) {
    Serial.println("WAV playback failed: invalid platform URL.");
    return false;
  }
  const String& host = endpoint.host;
  const uint16_t port = endpoint.port;
  const String path = platformRequestPath(endpoint, nullptr);

  // Drive the socket manually with WiFiClient. HTTPClient::end() crashes with a
  // LoadProhibited panic when the public tunnel drops mid-download, so we avoid
  // the library and send the GET ourselves (same approach as postVoiceAudio).
  auto transport = makePlatformHttpClient(endpoint);
  if (!transport) return false;
  WiFiClient& client = *transport;
  auto localBudget = platformIoBudget(20000, 3000);
  auto& budget = sharedBudget ? *sharedBudget : localBudget;
  const uint32_t previousIdle = budget.idleMs;
  struct RestoreIdle { bounded_http::Budget& value; uint32_t idle; ~RestoreIdle() { value.idleMs = idle; } } restore{budget, previousIdle};
  budget.idleMs = 3000;
  client.setTimeout(100);
  if (!budget.poll() || !client.connect(host.c_str(), port, 3000) || !budget.poll()) {
    Serial.printf("WAV playback failed: connect %s:%u.\n", host.c_str(), port);
    return false;
  }
  const String request = String("GET ") + path + " HTTP/1.1\r\nHost: " + host + ":" + port + "\r\nConnection: close\r\n\r\n";
  bounded_http::Headers headers;
  if (!bounded_http::writeAll(client, reinterpret_cast<const uint8_t*>(request.c_str()), request.length(), budget) ||
      !bounded_http::readHeaders(client, headers, budget) || headers.status != 200 || headers.chunked || headers.contentLength < 44) {
    Serial.printf("WAV playback failed: HTTP/framing status=%d.\n", headers.status);
    client.stop();
    return false;
  }
  const int64_t contentLength = headers.contentLength;

  uint8_t header[44];
  if (!bounded_http::readExact(client, header, sizeof(header), budget) ||
      memcmp(header, "RIFF", 4) != 0 || memcmp(header + 8, "WAVE", 4) != 0 ||
      memcmp(header + 12, "fmt ", 4) != 0 || memcmp(header + 36, "data", 4) != 0) {
    Serial.println("WAV playback failed: unsupported WAV header.");
    client.stop();
    return false;
  }

  const uint16_t audioFormat = readLe16(header + 20);
  const uint16_t channels = readLe16(header + 22);
  const uint32_t sampleRate = readLe32(header + 24);
  const uint16_t bitsPerSample = readLe16(header + 34);
  uint32_t remaining = readLe32(header + 40);
  // DashScope WAV files currently use 0x7fffff.. as a streaming-size
  // placeholder in RIFF/data headers. The HTTP Content-Length is authoritative.
  if (contentLength > static_cast<int64_t>(sizeof(header)) &&
      remaining > static_cast<uint32_t>(contentLength - sizeof(header))) {
    remaining = static_cast<uint32_t>(contentLength - sizeof(header));
  }
  const uint32_t totalAudioBytes = remaining;

  // The backend serves TTS as mu-law (0x7F / 8-bit, half the size) for the slow
  // 4G UART; PCM16 is still accepted for older clips. Both decode to PCM16 here
  // and are resampled to the fixed 16 kHz I2S clock.
  const bool isPcm16 = (audioFormat == 1 && bitsPerSample == 16);
  const bool isUlaw = (audioFormat == 0x7F && bitsPerSample == 8);
  if (channels != 1 || (!isPcm16 && !isUlaw) ||
      sampleRate < 8000 || sampleRate > 48000 || !remaining ||
      remaining > sampleRate * (isPcm16 ? 2UL : 1UL) * 20UL || (isPcm16 && remaining % 2)) {
    Serial.printf("WAV playback failed: fmt=%u, %luHz, %u-bit, %u-channel unsupported.\n",
                  audioFormat, static_cast<unsigned long>(sampleRate),
                  bitsPerSample, channels);
    client.stop();
    return false;
  }

  uint8_t buffer[512];
  // Must be >= buffer/2 for PCM16 AND >= buffer for mu-law (1 byte = 1 sample,
  // 1:1 resample at 16 kHz). A 512-entry array overflowed and corrupted the
  // adjacent String objects on the stack -> heap free() crash on return.
  int16_t pcm[1024];
  uint32_t resamplePhase = 0;
  while (remaining > 0 && budget.poll()) {
    const size_t readCount = min<uint32_t>(remaining, sizeof(buffer));
    // Wait for all requested bytes. Handles split WAV headers, one-byte PCM
    // fragments, temporary EAGAIN, disconnects and signed -1 reads safely.
    if (!bounded_http::readExact(client, buffer, readCount, budget)) break;

    size_t outputCount = 0;
    if (isPcm16) {
      for (size_t index = 0; index + 1 < readCount; index += 2) {
        const int16_t sourceSample = static_cast<int16_t>(
            static_cast<uint16_t>(buffer[index]) |
            (static_cast<uint16_t>(buffer[index + 1]) << 8));
        // Nearest-neighbor resampling keeps the proven 16 kHz I2S clock while
        // preserving the duration and intelligibility of 24 kHz TTS speech.
        resamplePhase += kSampleRate;
        while (resamplePhase >= sampleRate) {
          resamplePhase -= sampleRate;
          pcm[outputCount++] = sourceSample;
        }
      }
    } else {  // mu-law: each byte decodes through the shared kUlawTable
      for (size_t index = 0; index < readCount; ++index) {
        const int16_t sourceSample = kUlawTable[buffer[index]];
        resamplePhase += kSampleRate;
        while (resamplePhase >= sampleRate) {
          resamplePhase -= sampleRate;
          pcm[outputCount++] = sourceSample;
        }
      }
    }
    if (outputCount > 0) {
      if (!speakerWriteRaw(pcm, outputCount * sizeof(int16_t))) break;
    }
    remaining -= readCount;
  }

  i2s_zero_dma_buffer(I2S_NUM_0);
  client.stop();

  if (remaining != 0) {
    const uint32_t played = totalAudioBytes - remaining;
    Serial.printf("WAV playback ended early: %lu of %lu audio bytes received.\n",
                  static_cast<unsigned long>(played),
                  static_cast<unsigned long>(totalAudioBytes));
    return false;  // Never report an incomplete answer as a successful turn.
  }

  Serial.println("Cloud TTS WAV playback completed.");
  return true;
}
