#include "camera_cloud.h"
#include "camera_secrets.h"
#include <WiFi.h>
#include <NetworkClientSecure.h>
#include <memory>
#include "../../../firmware/include/bounded_http_io.h"
#include "../../../firmware/include/platform_server_trust.h"

#ifndef CAMERA_API_TLS
#define CAMERA_API_TLS true
#endif
namespace {
uint32_t cloudNow() { return millis(); }
void cloudWait(uint32_t ms) { delay(ms); }
}
bool cameraCloudRequest(const char* method, const String& path,
                        const String& contentType, const String& prefix,
                        const uint8_t* bytes, size_t count, const String& suffix,
                        int& status, String& response, uint32_t timeoutMs) {
  status = -1;
  response = "";
  if (!CAMERA_EDGE_DEVICE_TOKEN[0] || WiFi.status() != WL_CONNECTED || (count && !bytes)) return false;
  std::unique_ptr<WiFiClient> transport;
  if (CAMERA_API_TLS) {
    auto* secure = new (std::nothrow) NetworkClientSecure;
    if (!secure) return false;
    secure->setCACert(PLATFORM_SERVER_TRUST_PEM);
    secure->setHandshakeTimeout(6);
    transport.reset(secure);
  } else transport.reset(new (std::nothrow) WiFiClient);
  if (!transport) return false;
  auto& client = *transport;
  bounded_http::Budget budget(cloudNow, cloudWait, timeoutMs, 8000);
  client.setTimeout(100);
  if (!client.connect(CAMERA_API_HOST, CAMERA_API_PORT, 3000) || !budget.poll()) return false;
  const size_t length = prefix.length() + count + suffix.length();
  String headers = String(method) + " " + path + " HTTP/1.1\r\nHost: " + CAMERA_API_HOST + ":" + CAMERA_API_PORT +
      "\r\nX-Edge-Device-Token: " + CAMERA_EDGE_DEVICE_TOKEN + "\r\nConnection: close\r\n";
  if (strcmp(method, "GET")) headers += String("Content-Length: ") + static_cast<unsigned>(length) + "\r\n";
  if (contentType.length()) headers += "Content-Type: " + contentType + "\r\n";
  headers += "\r\n";
  auto send = [&](const String& value) {
    return bounded_http::writeAll(client, reinterpret_cast<const uint8_t*>(value.c_str()), value.length(), budget);
  };
  bool complete = send(headers) && send(prefix) && bounded_http::writeAll(client, bytes, count, budget) && send(suffix);
  bounded_http::Headers result;
  if (complete) complete = bounded_http::readHeaders(client, result, budget);
  if (complete) {
    status = result.status;
    if (status != 204) complete = bounded_http::readBody(client, result, budget, 16384,
      [&](const uint8_t* chunk, size_t size) { return response.concat(reinterpret_cast<const char*>(chunk), size); });
  }
  client.stop();
  Serial.printf("[CLOUD] method=%s status=%d complete=%d elapsed=%lu ms\n", method, status, complete,
                static_cast<unsigned long>(millis() - budget.started));
  return complete;
}
