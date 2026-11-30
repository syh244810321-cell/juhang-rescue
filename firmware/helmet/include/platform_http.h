#pragma once

#include <Arduino.h>
#include <WiFiClient.h>
#include <memory>
#include "bounded_http_io.h"

struct PlatformEndpoint {
  String host;
  uint16_t port = 0;
  String path;
  bool secure = false;
};

// HTTPS always verifies the provisioned certificate and server name. Plain
// HTTP is retained only for explicitly configured local development endpoints.
bool parsePlatformEndpoint(const String& url, PlatformEndpoint& endpoint);
std::unique_ptr<WiFiClient> makePlatformHttpClient(const PlatformEndpoint& endpoint);
String platformRequestPath(const PlatformEndpoint& endpoint, const char* suffix);
bounded_http::Budget platformIoBudget(uint32_t totalMs, uint32_t idleMs,
                                     bool (*poll)(void*) = nullptr, void* context = nullptr);
