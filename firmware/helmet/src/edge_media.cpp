#include "edge_media.h"

#include <Arduino.h>
#include <WiFi.h>
#include <atomic>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include "audio_output.h"
#include "microphone.h"
#include "platform_http.h"

#if __has_include("edge_media_secrets.h")
#include "edge_media_secrets.h"
#else
// A missing local configuration must never turn the normal helmet into a
// network microphone.  The example file documents the only settings needed.
constexpr bool EDGE_MEDIA_ENABLED = false;
constexpr char EDGE_MEDIA_BASE_URL[] = "";
constexpr char EDGE_MEDIA_DEVICE_ID[] = "helmet_01";
constexpr char EDGE_MEDIA_DEVICE_TOKEN[] = "";
#endif

namespace {
constexpr uint32_t kSampleRate = 16'000;
constexpr size_t kSamplesPerChunk = 1024;  // 64 ms PCM16 at 16 kHz
// Downlink is the priority path: it carries the command browser's voice to
// the helmet speaker.  It must stay alive when a local wake-word task owns the
// microphone or when the uplink briefly fails.
// Fast bench-test polling of an unreachable phone hotspot used to block the
// foreground loop repeatedly, making the clock jump and touch appear dead.
// A 64 ms PCM frame must be collected before the speaker DMA runs dry.  The
// old 250 ms browser-demo cadence is acceptable for queued TTS, but makes a
// wearable-to-wearable conversation sound broken.
// A 64 ms frame must be fetched again as soon as it has been played.  The
// former fixed 70 ms wait was added *in addition* to speaker playback, so a
// 64 ms browser frame arrived faster than the ESP could consume it and the
// server queue grew indefinitely.
constexpr unsigned long kDownlinkIdlePollMs = 35;
constexpr unsigned long kUplinkIntervalMs = 80;
constexpr unsigned long kUplinkRetryBackoffMs = 2'000;
constexpr unsigned long kDownlinkRetryBackoffMs = 5'000;

bool ready = false;
std::atomic<unsigned> pauseOwners{0};
SemaphoreHandle_t sessionLock = nullptr;
unsigned long lastDownlinkPollAt = 0;
unsigned long lastUplinkAt = 0;
unsigned long lastUplinkFailureAt = 0;
unsigned long lastDownlinkFailureAt = 0;
int32_t rawSamples[kSamplesPerChunk];
int16_t pcmSamples[kSamplesPerChunk];
unsigned long suppressUplinkUntil = 0;
constexpr int32_t kVoiceRmsThreshold = 6500;

using Endpoint = PlatformEndpoint;

bool parseEndpoint(Endpoint& endpoint) {
  return parsePlatformEndpoint(EDGE_MEDIA_BASE_URL, endpoint);
}

bool openRequest(WiFiClient& client, const char* method, const String& endpointPath,
                 size_t contentLength, int& status, int& responseLength) {
  Endpoint endpoint;
  if (!parseEndpoint(endpoint)) {
    Serial.println("[EDGE-MEDIA] request configuration is invalid.");
    return false;
  }
  // Phone hotspots can pause an idle TCP connection for more than 250 ms.
  // Uplink is tolerant because it only waits for a tiny 204 response; the
  // downlink must also survive the first response after the operator speaks.
  client.setTimeout(1500);
  if (!client.connect(endpoint.host.c_str(), endpoint.port, 1200)) {
    Serial.printf("[EDGE-MEDIA] downlink connect failed: %s:%u\n", endpoint.host.c_str(), endpoint.port);
    return false;
  }
  client.setNoDelay(true);
  const String path = platformRequestPath(endpoint, endpointPath.c_str());
  client.printf("%s %s HTTP/1.1\r\nHost: %s:%u\r\nConnection: close\r\nAccept: application/octet-stream\r\n"
                "X-Edge-Device-Token: %s\r\n",
                method, path.c_str(), endpoint.host.c_str(), endpoint.port, EDGE_MEDIA_DEVICE_TOKEN);
  if (contentLength > 0) client.printf("Content-Type: application/octet-stream\r\nContent-Length: %u\r\n", static_cast<unsigned>(contentLength));
  client.print("\r\n");
  auto budget = platformIoBudget(1500, 1500);
  bounded_http::Headers headers;
  if (!bounded_http::readHeaders(client, headers, budget)) {
    Serial.println("[EDGE-MEDIA] downlink invalid/timed-out HTTP headers");
    client.stop(); return false;
  }
  status = headers.status;
  responseLength = headers.contentLength > 0 && !headers.chunked ? static_cast<int>(headers.contentLength) : 0;
  return true;
}

bool sendUplink() {
  size_t bytesRead = 0;
  if (!micReadRawSamples(rawSamples, kSamplesPerChunk, &bytesRead, 180) || bytesRead == 0) return false;
  const size_t count = min(bytesRead / sizeof(int32_t), kSamplesPerChunk);
  int64_t squareSum = 0;
  for (size_t i = 0; i < count; ++i) {
    pcmSamples[i] = static_cast<int16_t>(rawSamples[i] >> 14);
    squareSum += static_cast<int32_t>(pcmSamples[i]) * pcmSamples[i];
  }
  // VOX gate: do not relay fan/wind/room noise during a hands-free intercom.
  // Returning success for silence is intentional; it must not trigger the
  // network failure backoff.
  const int32_t rms = static_cast<int32_t>(sqrt(static_cast<double>(squareSum) / count));
  if (rms < kVoiceRmsThreshold) return true;

  Endpoint endpoint;
  if (!parseEndpoint(endpoint)) return false;
  auto transport = makePlatformHttpClient(endpoint);
  if (!transport) return false;
  WiFiClient& client = *transport;
  client.setTimeout(endpoint.secure ? 1500 : 250);
  if (!client.connect(endpoint.host.c_str(), endpoint.port, endpoint.secure ? 3000 : 250)) return false;
  const String path = String("/api/edge-media/devices/") + EDGE_MEDIA_DEVICE_ID + "/uplink";
  const String requestPath = platformRequestPath(endpoint, path.c_str());
  client.printf("POST %s HTTP/1.1\r\nHost: %s:%u\r\nConnection: close\r\n"
                "X-Edge-Device-Token: %s\r\nContent-Type: application/octet-stream\r\n"
                "Content-Length: %u\r\n\r\n",
                requestPath.c_str(), endpoint.host.c_str(), endpoint.port, EDGE_MEDIA_DEVICE_TOKEN,
                static_cast<unsigned>(count * sizeof(int16_t)));
  client.write(reinterpret_cast<const uint8_t*>(pcmSamples), count * sizeof(int16_t));
  auto budget = platformIoBudget(1500, 1500);
  bounded_http::Headers headers;
  const bool complete = bounded_http::readHeaders(client, headers, budget);
  client.stop();
  return complete && headers.status == 204;
}

enum class DownlinkResult { kEmpty, kPlayed, kFailed };

DownlinkResult playNextDownlink() {
  Endpoint endpoint;
  if (!parseEndpoint(endpoint)) return DownlinkResult::kFailed;
  auto transport = makePlatformHttpClient(endpoint);
  if (!transport) return DownlinkResult::kFailed;
  WiFiClient& client = *transport;
  int status = 0;
  int responseLength = 0;
  const String path = String("/api/edge-media/devices/") + EDGE_MEDIA_DEVICE_ID + "/downlink";
  if (!openRequest(client, "GET", path, 0, status, responseLength)) return DownlinkResult::kFailed;
  if (status == 204) { client.stop(); return DownlinkResult::kEmpty; }
  if (status != 200 || responseLength <= 0 || responseLength > static_cast<int>(sizeof(pcmSamples)) || responseLength % 2 != 0) {
    Serial.printf("[EDGE-MEDIA] invalid downlink response: HTTP %d, %d bytes\n", status, responseLength);
    client.stop(); return DownlinkResult::kFailed;
  }
  size_t received = 0;
  const unsigned long deadline = millis() + 2'500;
  uint8_t* target = reinterpret_cast<uint8_t*>(pcmSamples);
  while (received < static_cast<size_t>(responseLength) && millis() < deadline) {
    const int count = client.read(target + received, responseLength - received);
    if (count > 0) received += static_cast<size_t>(count);
    else delay(1);
  }
  client.stop();
  if (received != static_cast<size_t>(responseLength)) return DownlinkResult::kFailed;
  // The open helmet speaker is close to INMP441.  While it is audible, mute
  // local VOX uplink for the frame plus a short release tail.  This creates a
  // hands-free, automatic turn-taking intercom instead of acoustic feedback.
  suppressUplinkUntil = millis() + static_cast<unsigned long>(received / 2) * 1000 / kSampleRate + 160;
  const bool played = speakerWriteRaw(pcmSamples, received);
  if (played) Serial.printf("[EDGE-MEDIA] playing web audio: %u bytes\n", static_cast<unsigned>(received));
  return played ? DownlinkResult::kPlayed : DownlinkResult::kFailed;
}
}  // namespace

void edgeMediaTask(void*);

bool initEdgeMedia() {
  if (!EDGE_MEDIA_ENABLED) {
    Serial.println("[EDGE-MEDIA] disabled (edge_media_secrets.h not configured).");
    return false;
  }
  sessionLock = xSemaphoreCreateRecursiveMutex();
  if (!sessionLock) return false;
  Endpoint endpoint;
  ready = parseEndpoint(endpoint) && EDGE_MEDIA_DEVICE_TOKEN[0] != '\0';
  Serial.printf("[EDGE-MEDIA] platform audio bridge r3 %s: %s (%lu Hz PCM16)\n", ready ? "ready" : "configuration invalid",
                ready ? EDGE_MEDIA_BASE_URL : "--", static_cast<unsigned long>(kSampleRate));
  if (ready && xTaskCreatePinnedToCore(edgeMediaTask, "edge_media", 6144,
                                       nullptr, 1, nullptr, 0) != pdPASS) {
    ready = false;
    Serial.println("[EDGE-MEDIA] task creation failed; disabled.");
  }
  return ready;
}

void updateEdgeMedia() {
  // Kept for the main-loop API. Network audio runs in edgeMediaTask so it can
  // never hold up LVGL input or display refresh.
}

void runEdgeMedia() {
  if (!ready || WiFi.status() != WL_CONNECTED) return;

  // Never make browser -> helmet speech depend on the helmet microphone.  The
  // I2S mic is legitimately busy during offline wake-word/voice capture, but
  // the MAX98357A speaker must still receive a command operator's voice.
  if (millis() - lastDownlinkPollAt < kDownlinkIdlePollMs) return;
  lastDownlinkPollAt = millis();
  if (millis() - lastDownlinkFailureAt < kDownlinkRetryBackoffMs) return;
  const DownlinkResult downlink = playNextDownlink();
  if (pauseOwners.load() != 0) return;
  if (downlink == DownlinkResult::kFailed) {
    lastDownlinkFailureAt = millis();
    Serial.println("[EDGE-MEDIA] downlink request failed; continuing to poll.");
    return;
  }
  // speakerWriteRaw blocks until the PCM frame has been written.  When a
  // frame was played, do not add another artificial idle wait before asking
  // the LAN bridge for the next one.  When the queue is empty, keep a modest
  // cadence instead of issuing a tight loop of empty HTTP requests.
  if (downlink == DownlinkResult::kPlayed) lastDownlinkPollAt = millis() - kDownlinkIdlePollMs;

  // Uplink is opportunistic.  Keep a modest cadence and back it off on error
  // so a failed microphone/network read cannot consume the main loop.
  if (millis() - lastUplinkAt >= kUplinkIntervalMs &&
      millis() - lastUplinkFailureAt >= kUplinkRetryBackoffMs &&
      static_cast<long>(millis() - suppressUplinkUntil) >= 0) {
    lastUplinkAt = millis();
    if (!sendUplink()) {
      lastUplinkFailureAt = millis();
      Serial.println("[EDGE-MEDIA] uplink unavailable; browser-to-helmet audio remains active.");
    }
  }
}

void edgeMediaTask(void*) {
  for (;;) {
    if (pauseOwners.load() == 0 && sessionLock &&
        xSemaphoreTakeRecursive(sessionLock, 0) == pdTRUE) {
      if (pauseOwners.load() == 0) runEdgeMedia();
      xSemaphoreGiveRecursive(sessionLock);
    }
    vTaskDelay(pdMS_TO_TICKS(20));
  }
}

ScopedEdgeMediaPause::ScopedEdgeMediaPause() {
  pauseOwners.fetch_add(1);
  if (!sessionLock) { acquired_ = true; return; }
  locked_ = xSemaphoreTakeRecursive(sessionLock, pdMS_TO_TICKS(6000)) == pdTRUE;
  acquired_ = locked_;
}
ScopedEdgeMediaPause::~ScopedEdgeMediaPause() {
  if (locked_) xSemaphoreGiveRecursive(sessionLock);
  pauseOwners.fetch_sub(1);
}
