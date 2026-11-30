#include "cloud_relay.h"

#include <Arduino.h>
#include <HTTPClient.h>
#include <WiFi.h>
#include <WiFiClient.h>
#include <ArduinoJson.h>

#include "audio_output.h"
#include "cloud_secrets.h"
#include "microphone.h"
#include "helmet_network.h"
#include "platform_http.h"

String extractJsonString(const String& json, const String& key) {
  JsonDocument document;
  if (deserializeJson(document, json)) return "";
  if (key == "url") {
    if (document["audio"]["url"].is<const char*>()) return document["audio"]["url"].as<String>();
    return document["url"].as<String>();
  }
  return document[key].as<String>();
}

namespace {
// User-facing budget, not an assertion about model-provider latency. One
// shared deadline covers upload, response framing and answer playback.
constexpr uint32_t kVoiceRelayResponseTimeoutMs = 35000;
constexpr uint32_t kShortRelayResponseTimeoutMs = 12000;

bool relayRequest(const char* suffix, const String& prefix, const String& payload,
                  const String& postfix, String& responseBody, int& statusCode,
                  bounded_http::Budget& budget) {
  responseBody = "";
  statusCode = -1;
  PlatformEndpoint endpoint;
  if (!parsePlatformEndpoint(CLOUD_RELAY_URL, endpoint) || !budget.poll()) return false;
  auto transport = makePlatformHttpClient(endpoint);
  if (!transport) return false;
  WiFiClient& client = *transport;
  client.setTimeout(100);
  // The connect overload also bounds mbedTLS socket writes (Stream::setTimeout
  // alone does not change that timeout in this Arduino core).
  if (!client.connect(endpoint.host.c_str(), endpoint.port, 3000) || !budget.poll()) return false;
  const String path = platformRequestPath(endpoint, suffix);
  const size_t length = prefix.length() + payload.length() + postfix.length();
  const String headers = String("POST ") + path + " HTTP/1.1\r\nHost: " + endpoint.host + ":" + endpoint.port +
      "\r\nContent-Type: application/json; charset=utf-8\r\nX-Device-Token: " + CLOUD_RELAY_TOKEN +
      "\r\nContent-Length: " + static_cast<unsigned>(length) + "\r\nConnection: close\r\n\r\n";
  auto send = [&](const String& value) {
    return bounded_http::writeAll(client, reinterpret_cast<const uint8_t*>(value.c_str()), value.length(), budget);
  };
  bool ok = send(headers) && send(prefix) && send(payload) && send(postfix);
  bounded_http::Headers response;
  if (ok) ok = bounded_http::readHeaders(client, response, budget);
  if (ok) {
    statusCode = response.status;
    ok = bounded_http::readBody(client, response, budget, 8192,
        [&](const uint8_t* bytes, size_t count) { return responseBody.concat(reinterpret_cast<const char*>(bytes), count); });
  }
  client.stop();
  Serial.printf("[voice-http] path=%s status=%d complete=%d bytes=%u elapsed=%lu ms\n",
      suffix, statusCode, ok, static_cast<unsigned>(responseBody.length()),
      static_cast<unsigned long>(budget.now() - budget.started));
  return ok;
}

bool playRelayVoiceResponse(const String& responseBody) {
  const String audioUrl = extractJsonString(responseBody, "url");
  if (!audioUrl.length()) {
    Serial.println("Voice turn failed: TTS URL not found.");
    return false;
  }
  Serial.println("Cloud reply received. Downloading TTS audio...");
  return playWavFromHttpUrl(audioUrl);
}
}  // namespace

bool postVoiceAudio(const String& audioBase64, String& responseBody,
                    int& statusCode, bounded_http::Budget* sharedBudget) {
  const String jsonStart =
      "{\"audioBase64\":\"";
  const String jsonEnd =
      "\",\"mimeType\":\"audio/wav\",\"helmet\":{\"event\":\"normal\",\"network\":\"connected\"},\"vest\":{}}";
  auto local = platformIoBudget(kVoiceRelayResponseTimeoutMs, 20000);
  return relayRequest("/api/voice-turn", jsonStart, audioBase64, jsonEnd,
                      responseBody, statusCode, sharedBudget ? *sharedBudget : local);
}

bool postRelayJson(const char* path, const String& jsonBody,
                   String& responseBody, int& statusCode, bounded_http::Budget* sharedBudget) {
  auto local = platformIoBudget(kShortRelayResponseTimeoutMs, 8000);
  return relayRequest(path, "", jsonBody, "", responseBody, statusCode,
                      sharedBudget ? *sharedBudget : local);
}

void checkCloudRelayHealth() {
  if (!isNetworkConnected()) {
    Serial.println("Cloud relay check skipped: Wi-Fi is not connected.");
    return;
  }

  PlatformEndpoint endpoint;
  if (!parsePlatformEndpoint(CLOUD_RELAY_URL, endpoint)) return;
  auto transport = makePlatformHttpClient(endpoint);
  if (!transport) return;
  WiFiClient& client = *transport;
  HTTPClient http;
  const String url = String(CLOUD_RELAY_URL) + "/health";
  if (!http.begin(client, url)) {
    Serial.println("Cloud relay check failed: HTTP client setup error.");
    return;
  }

  const int statusCode = http.GET();
  const String responseBody = statusCode > 0 ? http.getString() : "";
  http.end();

  if (statusCode == HTTP_CODE_OK) {
    Serial.printf("{\"device_id\":\"helmet_01\",\"cloud_relay\":\"reachable\",\"status\":%d}\n",
                  statusCode);
    return;
  }

  Serial.printf("Cloud relay check failed: HTTP status %d. %s\n", statusCode,
                responseBody.c_str());
}

void requestCloudTextTurn() {
  if (!isNetworkConnected()) {
    Serial.println("Cloud question skipped: Wi-Fi is not connected.");
    return;
  }

  PlatformEndpoint endpoint;
  if (!parsePlatformEndpoint(CLOUD_RELAY_URL, endpoint)) return;
  auto transport = makePlatformHttpClient(endpoint);
  if (!transport) return;
  WiFiClient& client = *transport;
  HTTPClient http;
  const String url = String(CLOUD_RELAY_URL) + "/api/text-turn";
  if (!http.begin(client, url)) {
    Serial.println("Cloud question failed: HTTP client setup error.");
    return;
  }

  http.addHeader("Content-Type", "application/json; charset=utf-8");
  http.addHeader("X-Device-Token", CLOUD_RELAY_TOKEN);

  // This first cloud test is intentionally fixed and concise. Free dialogue
  // will be connected after microphone recording and WAV upload are ready.
  const String requestBody =
      "{\"question\":\"What should a rescue helmet user confirm first for "
      "safety? Reply in concise Chinese.\",\"helmet\":{\"event\":\"normal\","
      "\"network\":\"connected\"},\"vest\":{}}";
  const int statusCode = http.POST(requestBody);
  const String responseBody = statusCode > 0 ? http.getString() : "";
  http.end();

  if (statusCode == HTTP_CODE_OK) {
    Serial.printf("{\"device_id\":\"helmet_01\",\"cloud_text_turn\":%s}\n",
                  responseBody.c_str());
    return;
  }

  Serial.printf("Cloud question failed: HTTP status %d. %s\n", statusCode,
                responseBody.c_str());
}

void requestCloudVoiceTurn() {
  if (!isNetworkConnected()) {
    Serial.println("Cloud voice test skipped: Wi-Fi is not connected.");
    return;
  }

  PlatformEndpoint endpoint;
  if (!parsePlatformEndpoint(CLOUD_RELAY_URL, endpoint)) return;
  auto transport = makePlatformHttpClient(endpoint);
  if (!transport) return;
  WiFiClient& client = *transport;
  HTTPClient http;
  const String url = String(CLOUD_RELAY_URL) + "/api/text-voice";
  if (!http.begin(client, url)) {
    Serial.println("Cloud voice test failed: HTTP client setup error.");
    return;
  }

  http.setTimeout(45000);
  http.addHeader("Content-Type", "application/json; charset=utf-8");
  http.addHeader("X-Device-Token", CLOUD_RELAY_TOKEN);
  const String requestBody =
      "{\"question\":\"Give one concise rescue safety reminder in Chinese.\","
      "\"helmet\":{\"event\":\"normal\",\"network\":\"connected\"},"
      "\"vest\":{}}";
  const int statusCode = http.POST(requestBody);
  const String responseBody = statusCode > 0 ? http.getString() : "";
  http.end();

  if (statusCode != HTTP_CODE_OK) {
    Serial.printf("Cloud voice test failed: HTTP status %d. %s\n", statusCode,
                  responseBody.c_str());
    return;
  }

  playRelayVoiceResponse(responseBody);
}

void requestCloudMicrophoneTurn() {
  if (!isNetworkConnected()) {
    Serial.println("Voice turn skipped: Wi-Fi is not connected.");
    return;
  }

  Serial.println("Voice turn: recording starts in 800 ms.");
  delay(800);
  playAudioRecordStartCue();
  delay(180);
  Serial.println("Voice turn: speak now for 3 seconds.");
  String audioBase64;
  if (!captureMicrophoneWavBase64(audioBase64)) return;

  Serial.println("Voice turn: uploading audio for ASR + Qwen + TTS.");
  Serial.printf("Voice turn free heap before upload: %u bytes.\n",
                static_cast<unsigned>(ESP.getFreeHeap()));
  String responseBody;
  int statusCode = -1;
  const bool requestSent = postVoiceAudio(audioBase64, responseBody, statusCode);
  audioBase64 = "";

  if (!requestSent || statusCode != HTTP_CODE_OK) {
    Serial.printf("Voice turn failed: HTTP status %d. %s\n", statusCode,
                  responseBody.c_str());
    return;
  }

  const String transcript = extractJsonString(responseBody, "transcript");
  if (transcript.length()) Serial.printf("Voice transcript: %s\n", transcript.c_str());
  playRelayVoiceResponse(responseBody);
}
