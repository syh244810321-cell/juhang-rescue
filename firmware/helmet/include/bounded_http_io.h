#pragma once

// Platform-independent HTTP framing and deadline handling. The same code is
// exercised by the native fault-injection tests; it never treats a negative
// socket read as an unsigned byte count.
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdlib.h>
#include <ctype.h>
#include <algorithm>

namespace bounded_http {
struct Budget {
  uint32_t (*now)();
  void (*sleep)(uint32_t);
  uint32_t started;
  uint32_t totalMs;
  uint32_t idleMs;
  bool (*keepGoing)(void*) = nullptr;
  void* context = nullptr;
  bool cancelled = false;

  Budget(uint32_t (*clock)(), void (*wait)(uint32_t), uint32_t total,
         uint32_t idle, bool (*poll)(void*) = nullptr, void* data = nullptr)
      : now(clock), sleep(wait), started(clock()), totalMs(total), idleMs(idle),
        keepGoing(poll), context(data) {}
  bool poll() {
    if (cancelled || static_cast<uint32_t>(now() - started) >= totalMs) return false;
    if (keepGoing && !keepGoing(context)) { cancelled = true; return false; }
    return static_cast<uint32_t>(now() - started) < totalMs;
  }
};

template <class Client>
int readSome(Client& client, uint8_t* output, size_t capacity, Budget& budget) {
  if (!capacity) return 0;
  const uint32_t started = budget.now();
  while (budget.poll()) {
    const int available = client.available();
    if (available > 0) {
      const size_t requested = std::min(capacity, static_cast<size_t>(available));
      const int count = client.read(output, requested);
      if (count > 0) return static_cast<size_t>(count) <= requested ? count : -1;
      // A TLS read can race with available(). Negative/zero is not payload.
    }
    if (!client.connected()) return 0;
    if (static_cast<uint32_t>(budget.now() - started) >= budget.idleMs) return -1;
    budget.sleep(2);
  }
  return -1;
}

template <class Client>
bool readExact(Client& client, uint8_t* output, size_t size, Budget& budget) {
  size_t received = 0;
  while (received < size) {
    const int count = readSome(client, output + received, size - received, budget);
    if (count <= 0) return false;
    received += static_cast<size_t>(count);
  }
  return true;
}

template <class Client>
bool writeAll(Client& client, const uint8_t* data, size_t size, Budget& budget) {
  size_t sent = 0;
  uint32_t lastProgress = budget.now();
  while (sent < size && budget.poll()) {
    const size_t requested = std::min<size_t>(1024, size - sent);
    const size_t count = client.write(data + sent, requested);
    if (count > requested) return false;
    if (count) { sent += count; lastProgress = budget.now(); }
    else {
      if (!client.connected() || static_cast<uint32_t>(budget.now() - lastProgress) >= budget.idleMs) return false;
      budget.sleep(2);
    }
  }
  return sent == size && budget.poll();
}

template <class Client>
bool readLine(Client& client, char* output, size_t capacity, Budget& budget) {
  size_t size = 0;
  while (size + 1 < capacity) {
    uint8_t byte;
    if (!readExact(client, &byte, 1, budget) || byte == 0) return false;
    if (byte == '\n') {
      if (size && output[size - 1] == '\r') --size;
      output[size] = 0;
      return true;
    }
    output[size++] = static_cast<char>(byte);
  }
  return false;
}

struct Headers {
  int status = -1;
  int64_t contentLength = -1;
  bool chunked = false;
};

template <class Client>
bool readHeaders(Client& client, Headers& headers, Budget& budget) {
  headers = Headers{};
  char line[512];
  if (!readLine(client, line, sizeof(line), budget) ||
      (strncmp(line, "HTTP/1.1 ", 9) && strncmp(line, "HTTP/1.0 ", 9)) ||
      strlen(line) < 12 || !isdigit(line[9]) || !isdigit(line[10]) || !isdigit(line[11])) return false;
  headers.status = (line[9]-'0')*100 + (line[10]-'0')*10 + line[11]-'0';
  for (unsigned index = 0; index < 64; ++index) {
    if (!readLine(client, line, sizeof(line), budget)) return false;
    if (!line[0]) return !(headers.chunked && headers.contentLength >= 0);
    for (char* p = line; *p; ++p) *p = static_cast<char>(tolower(static_cast<unsigned char>(*p)));
    if (!strncmp(line, "content-length:", 15)) {
      char* end = nullptr;
      const char* value = line + 15;
      while (*value == ' ' || *value == '\t') ++value;
      if (!isdigit(static_cast<unsigned char>(*value))) return false;
      const unsigned long size = strtoul(value, &end, 10);
      while (*end == ' ' || *end == '\t') ++end;
      if (*end || size > 8UL*1024*1024 || (headers.contentLength >= 0 && headers.contentLength != size)) return false;
      headers.contentLength = size;
    } else if (!strncmp(line, "transfer-encoding:", 18)) {
      const char* value = line + 18;
      while (*value == ' ' || *value == '\t') ++value;
      if (strcmp(value, "chunked")) return false;
      headers.chunked = true;
    }
  }
  return false;
}

// Sink returns false on allocation failure. Stop on the HTTP message boundary,
// not on TCP close: HTTPS keep-alive must not add another 26-second wait.
template <class Client, class Sink>
bool readBody(Client& client, const Headers& headers, Budget& budget,
              size_t maximum, Sink append) {
  uint8_t buffer[256];
  size_t total = 0;
  auto consume = [&](size_t remaining) {
    while (remaining) {
      const size_t count = std::min(remaining, sizeof(buffer));
      if (!readExact(client, buffer, count, budget) || !append(buffer, count)) return false;
      remaining -= count; total += count;
    }
    return true;
  };
  if (headers.chunked) {
    char line[512];
    for (;;) {
      if (!readLine(client, line, sizeof(line), budget) || !isxdigit(static_cast<unsigned char>(line[0]))) return false;
      char* end = nullptr;
      const unsigned long count = strtoul(line, &end, 16);
      if ((*end && *end != ';') || count > maximum - total) return false;
      if (!count) {
        for (unsigned trailers = 0; trailers < 16; ++trailers) {
          if (!readLine(client, line, sizeof(line), budget)) return false;
          if (!line[0]) return true;
        }
        return false;
      }
      if (!consume(count)) return false;
      uint8_t crlf[2];
      if (!readExact(client, crlf, 2, budget) || crlf[0] != '\r' || crlf[1] != '\n') return false;
    }
  }
  if (headers.contentLength >= 0) {
    return static_cast<uint64_t>(headers.contentLength) <= maximum && consume(static_cast<size_t>(headers.contentLength));
  }
  for (;;) {
    const int count = readSome(client, buffer, sizeof(buffer), budget);
    if (!count) return true;
    if (count < 0 || static_cast<size_t>(count) > maximum - total || !append(buffer, static_cast<size_t>(count))) return false;
    total += count;
  }
}
}  // namespace bounded_http
