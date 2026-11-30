#include "platform_http.h"

#include <NetworkClientSecure.h>
#include <new>

#include "platform_server_trust.h"

bool parsePlatformEndpoint(const String& url, PlatformEndpoint& endpoint) {
  endpoint = PlatformEndpoint{};
  String raw = url;
  raw.trim();
  if (raw.indexOf('\r') >= 0 || raw.indexOf('\n') >= 0) return false;
  if (raw.startsWith("https://")) {
    endpoint.secure = true;
    endpoint.port = 443;
    raw.remove(0, 8);
  } else if (raw.startsWith("http://")) {
    endpoint.port = 80;
    raw.remove(0, 7);
  } else {
    return false;
  }
  const int slash = raw.indexOf('/');
  const String authority = slash < 0 ? raw : raw.substring(0, slash);
  endpoint.path = slash < 0 ? "" : raw.substring(slash);
  while (endpoint.path.endsWith("/")) endpoint.path.remove(endpoint.path.length() - 1);
  if (!authority.length() || authority.indexOf('@') >= 0 ||
      authority.indexOf('?') >= 0 || authority.indexOf('#') >= 0 ||
      authority.indexOf(' ') >= 0 || authority.indexOf('\\') >= 0) return false;
  const int colon = authority.lastIndexOf(':');
  endpoint.host = colon < 0 ? authority : authority.substring(0, colon);
  if (colon >= 0) {
    const String value = authority.substring(colon + 1);
    if (!value.length() || value.length() > 5) return false;
    unsigned long port = 0;
    for (size_t i = 0; i < value.length(); ++i) {
      if (value[i] < '0' || value[i] > '9') return false;
      port = port * 10 + value[i] - '0';
    }
    if (port == 0 || port > 65535) return false;
    endpoint.port = static_cast<uint16_t>(port);
  }
  // These deployments use IPv4 or DNS names, not bracketed IPv6 literals.
  return endpoint.host.length() > 0 && endpoint.host.indexOf(':') < 0 &&
         endpoint.path.indexOf('#') < 0;
}

std::unique_ptr<WiFiClient> makePlatformHttpClient(const PlatformEndpoint& endpoint) {
  if (!endpoint.secure) return std::unique_ptr<WiFiClient>(new (std::nothrow) WiFiClient());
  auto* client = new (std::nothrow) NetworkClientSecure();
  if (client == nullptr) return {};
  client->setCACert(PLATFORM_SERVER_TRUST_PEM);
  client->setHandshakeTimeout(6);
  return std::unique_ptr<WiFiClient>(client);
}

String platformRequestPath(const PlatformEndpoint& endpoint, const char* suffix) {
  String path = endpoint.path;
  if (suffix != nullptr && suffix[0] != '\0') {
    if (suffix[0] != '/') path += '/';
    path += suffix;
  }
  return path.length() ? path : String("/");
}

namespace {
uint32_t platformNow() { return millis(); }
void platformWait(uint32_t ms) { delay(ms); }
}
bounded_http::Budget platformIoBudget(uint32_t totalMs, uint32_t idleMs,
                                     bool (*poll)(void*), void* context) {
  return bounded_http::Budget(platformNow, platformWait, totalMs, idleMs, poll, context);
}
