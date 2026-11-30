#include "ct511n.h"
#include <time.h>

#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#include "config.h"
#include "headlamp.h"
#include "mqtt_client.h"
#include "mqtt_secrets.h"
#include "signal_strip.h"

namespace {
SemaphoreHandle_t uartLock = nullptr;
bool lastGpsValid = false;
unsigned long lastGpsFixMs = 0;
float lastGpsLat = 0.0f;
float lastGpsLon = 0.0f;

// Pulls "key":"value" out of a clean JSON string (value must not contain ").
bool jsonStringField(const String& json, const char* key, String& out) {
  const String pattern = String("\"") + key + "\":\"";
  const int start = json.indexOf(pattern);
  if (start < 0) return false;
  const int valueStart = start + pattern.length();
  const int end = json.indexOf('"', valueStart);
  if (end < 0) return false;
  out = json.substring(valueStart, end);
  return true;
}

// Parses an async +MSUB: "topic",<len> bytes,"<payload>" line, returning the
// topic and the payload (unescaped). The module escapes inner quotes as \".
bool parseMsub(const String& line, String& topic, String& payload) {
  const int msub = line.indexOf("+MSUB:");
  if (msub < 0) return false;
  const int firstQuote = line.indexOf('"', msub);
  if (firstQuote < 0) return false;
  const int topicEnd = line.indexOf('"', firstQuote + 1);
  if (topicEnd < 0) return false;
  topic = line.substring(firstQuote + 1, topicEnd);
  const int comma = line.indexOf("bytes,", topicEnd);
  if (comma < 0) return false;
  const int open = line.indexOf('"', comma);
  if (open < 0) return false;
  const String body = line.substring(open + 1);
  int close = -1;
  for (int i = body.length() - 1; i >= 0; --i) {
    if (body[i] == '"' && (i == 0 || body[i - 1] != '\\')) { close = i; break; }
  }
  if (close < 0) return false;
  payload = body.substring(0, close);
  payload.replace("\\\"", "\"");
  return true;
}

// Sends an AT line and waits (logging every line) until one matches `marker`.
// On match, copies that line into out. Used to capture +GPSST / +CCLK replies.
bool queryLine(const char* command, const char* marker,
               char* out, size_t outSize, uint32_t timeoutMs) {
  Serial2.print(command);
  Serial2.print("\r\n");
  Serial.printf("[CT511N] > %s\n", command);
  const unsigned long start = millis();
  String line;
  while (millis() - start < timeoutMs) {
    while (Serial2.available()) {
      const char c = static_cast<char>(Serial2.read());
      if (c == '\n') {
        line.trim();
        if (line.length() > 0) {
          Serial.printf("[CT511N] %s\n", line.c_str());
          if (line.indexOf(marker) >= 0) {
            if (out != nullptr && outSize > 0) {
              strncpy(out, line.c_str(), outSize - 1);
              out[outSize - 1] = '\0';
            }
            return true;
          }
        }
        line = "";
      } else {
        line += c;
      }
    }
    delay(1);
  }
  return false;
}

bool waitForReply(const char* needle, uint32_t timeoutMs) {
  char scratch[16];
  return queryLine("", needle, scratch, sizeof(scratch), timeoutMs);
}

bool lockUart(uint32_t timeoutMs = 1000) {
  return uartLock != nullptr &&
         xSemaphoreTake(uartLock, pdMS_TO_TICKS(timeoutMs)) == pdTRUE;
}

void unlockUart() {
  if (uartLock != nullptr) xSemaphoreGive(uartLock);
}

// Publishes a command ACK over 4G (same format the command centre expects).
void publishCommandAck(const String& requestId, const String& command, bool ok) {
  char ts[32] = "1970-01-01T00:00:00+08:00";
  ct511n_get_time(ts, sizeof(ts));
  char payload[220];
  snprintf(payload, sizeof(payload),
           "{\"requestId\":\"%s\",\"command\":\"%s\",\"status\":\"%s\","
           "\"executedAt\":\"%s\"}",
           requestId.c_str(), command.c_str(), ok ? "SUCCESS" : "FAILED", ts);
  ct511n_publish("rescue/helmet/helmet_01/ack", payload);
}

// Executes a command received over 4G (mirrors the WiFi MQTT command set).
void execute4gCommand(const String& requestId, const String& command) {
  bool ok = true;
  if (command == "WARNING_LIGHT_ON") {
    setSignalStripWarning(true);
  } else if (command == "WARNING_LIGHT_OFF") {
    setSignalStripWarning(false);
  } else if (command == "HEADLAMP_ON") {
    setHeadlampMode(HeadlampMode::ForceOn);
  } else if (command == "HEADLAMP_OFF") {
    setHeadlampMode(HeadlampMode::ForceOff);
  } else if (command == "HEADLAMP_AUTO") {
    setHeadlampMode(HeadlampMode::Auto);
  } else if (command == "STATUS_REPORT") {
    // No-op here; the ACK below reports success.
  } else {
    ok = false;
  }
  Serial.printf("[4G] command=%s ok=%d\n", command.c_str(), ok ? 1 : 0);
  publishCommandAck(requestId, command, ok);
}

// Reads pending async +MSUB lines (commands) and executes the first one.
void pollCommands() {
  String line;
  if (!lockUart()) return;
  while (Serial2.available()) {
    const char c = static_cast<char>(Serial2.read());
    if (c == '\n') {
      line.trim();
      if (line.length() > 0) {
        Serial.printf("[CT511N] %s\n", line.c_str());
        if (line.startsWith("+MSUB:")) {
          String topic, payload;
          if (parseMsub(line, topic, payload)) {
            if (topic.endsWith("/command")) {
              String requestId, command;
              if (jsonStringField(payload, "requestId", requestId) &&
                  jsonStringField(payload, "command", command)) {
                unlockUart();  // execute + ACK need the UART for the publish
                execute4gCommand(requestId, command);
                return;
              }
            } else if (topic.endsWith("/dispatch")) {
              String requestId, title;
              if (jsonStringField(payload, "requestId", requestId) &&
                  jsonStringField(payload, "title", title)) {
                unlockUart();
                queueDispatch(requestId.c_str(), title.c_str());
                return;
              }
            } else if (topic.endsWith("/guidance")) {
              String text;
              if (jsonStringField(payload, "text", text)) {
                unlockUart();
                queueGuidance(text.c_str());
                return;
              }
            }
          }
        }
      }
      line = "";
    } else {
      line += c;
    }
  }
  unlockUart();
}

// The background 4G task: auto-connect MQTT (retrying with a radio bounce on
// ERROR 902), then publish GNSS telemetry every ~15 s. Commands, SOS and voice
// intentionally stay on the ESP32's Wi-Fi client.
static void ct511n4gTask(void* argument) {
  (void)argument;
  vTaskDelay(pdMS_TO_TICKS(4000));  // let the module settle after power-on
  ct511n_send_at("AT+MGPSC=1", 3000);        // start the GNSS engine
  ct511n_send_at("AT+MGPSGET=ALL,0", 2000);  // stop the NMEA flood on the UART
  bool connected = false;
  unsigned long lastTelemetryMs = 0;
  for (;;) {
    if (!connected) {
      Serial.println("[4G] connecting MQTT...");
      connected = ct511n_mqtt_connect(CT511N_BROKER_HOST, CT511N_BROKER_PORT,
                                      CT511N_MQTT_CLIENT_ID, MQTT_USERNAME,
                                      MQTT_PASSWORD);
      if (!connected) {
        vTaskDelay(pdMS_TO_TICKS(30000));  // retry in 30 s
        continue;
      }
      Serial.println("[4G] MQTT connected; GNSS telemetry enabled.");
      lastTelemetryMs = millis();
    }

    if (millis() - lastTelemetryMs >= 15000) {
      lastTelemetryMs = millis();
      float lat = 0.0f, lon = 0.0f;
      const bool haveFix = ct511n_get_gps(&lat, &lon);
      char ts[32] = "";
      const time_t syncedNow = time(nullptr);
      if (syncedNow >= 1700000000) {
        tm local{}; localtime_r(&syncedNow, &local);
        strftime(ts, sizeof(ts), "%Y-%m-%dT%H:%M:%S+08:00", &local);
      } else if (!ct511n_get_time(ts, sizeof(ts))) {
        Serial.println("[4G] telemetry deferred: waiting for valid device time");
        continue;
      }

      char payload[320];
      // heartRate/spo2 come from the MAX30102 module (teammate's helmet). Until
      // the reader is wired here, send null — the backend accepts null.
      const int heartRate = -1;  // TODO: readHeartRate() from the MAX30102 module
      const int spo2 = -1;       // TODO: readSpo2()
      snprintf(payload, sizeof(payload),
               "{\"deviceId\":\"%s\",\"timestamp\":\"%s\","
               "\"latitude\":%.6f,\"longitude\":%.6f,"
               "\"heartRate\":%s,\"spo2\":%s}",
               MQTT_DEVICE_ID, ts, haveFix ? lat : 0.0, haveFix ? lon : 0.0,
               heartRate >= 0 ? String(heartRate).c_str() : "null",
               spo2 >= 0 ? String(spo2).c_str() : "null");

      char telemetryTopic[96];
      snprintf(telemetryTopic, sizeof(telemetryTopic),
               "rescue/helmet/%s/telemetry", MQTT_DEVICE_ID);
      const bool ok = ct511n_publish(telemetryTopic, payload);
      Serial.printf("[4G] telemetry sent=%d fix=%d lat=%.4f lon=%.4f\n",
                    ok ? 1 : 0, haveFix ? 1 : 0, lat, lon);
      if (!ok) connected = false;  // publish failed -> reconnect next loop
    }
    vTaskDelay(pdMS_TO_TICKS(50));
  }
}
}  // namespace

void ct511n_init() {
  Serial2.begin(115200, SERIAL_8N1, PIN_CT511N_RX, PIN_CT511N_TX);
  uartLock = xSemaphoreCreateMutex();
  delay(200);
  Serial.printf("[CT511N] Serial2 ready (TX=GPIO%d RX=GPIO%d). AT handshake...\n",
                PIN_CT511N_TX, PIN_CT511N_RX);
  const bool atOk = ct511n_send_at("AT", 2000);
  Serial.printf("[GPS] init AT=%d\n", atOk ? 1 : 0);
  // Start the GNSS engine and stop the NMEA flood so it does not interfere with
  // the UART. The optional 4G task is started by main.cpp after this handshake.
  const bool gpsOn = ct511n_send_at("AT+MGPSC=1", 3000);
  Serial.printf("[GPS] init MGPSC=%d\n", gpsOn ? 1 : 0);
  const bool stopNmea = ct511n_send_at("AT+MGPSGET=ALL,0", 2000);
  Serial.printf("[GPS] init MGPSGET=%d\n", stopNmea ? 1 : 0);
}

bool ct511n_start_task(void) {
  if (xTaskCreate(ct511n4gTask, "ct511n_4g", 4096, nullptr, 2, nullptr) != pdPASS) {
    Serial.println("[4G] task creation failed.");
    return false;
  }
  Serial.println("[4G] background task started.");
  return true;
}

bool ct511n_send_at(const char* command, uint32_t timeoutMs) {
  if (!lockUart()) return false;
  // The M-commands always reply "OK" (then often a "+XXX: SUCCESS" line, which
  // stays in the buffer and is logged by the next read). Checking "OK" alone is
  // sufficient and avoids sending an extra bare line on error paths.
  char scratch[16];
  const bool result = queryLine(command, "OK", scratch, sizeof(scratch), timeoutMs);
  unlockUart();
  return result;
}

bool ct511n_get_gps(float* lat, float* lon) {
  if (!lockUart()) return false;
  char line[96];
  const bool got = queryLine("AT+GPSST", "+GPSST:", line, sizeof(line), 3000);
  unlockUart();
  Serial.printf("[GPS] raw GPSST: got=%d line='%s'\n", got ? 1 : 0, line);
  if (!got) return false;
  // Format: +GPSST: <status>, <fix>, <lon>, <lat>, <alt>, <speed>, <sat>; ...
  const char* p = strchr(line, ':');
  if (p == nullptr) return false;
  ++p;
  float vals[4];
  int idx = 0;
  while (idx < 4 && *p != '\0') {
    while (*p == ' ' || *p == ',') ++p;
    vals[idx] = strtof(p, const_cast<char**>(&p));
    ++idx;
  }
  if (vals[0] < 1.0f || vals[1] < 1.0f) return false;  // not a valid fix
  *lon = vals[2];
  *lat = vals[3];
  if (!isfinite(*lat) || !isfinite(*lon) || fabsf(*lat) > 90 || fabsf(*lon) > 180 || (*lat == 0 && *lon == 0)) return false;
  lastGpsLon = *lon;
  lastGpsLat = *lat;
  lastGpsValid = true;
  lastGpsFixMs = millis();
  return true;
}

bool ct511n_last_gps(float* lat, float* lon) {
  if (!lastGpsValid || millis() - lastGpsFixMs > 60000) return false;
  if (lat != nullptr) *lat = lastGpsLat;
  if (lon != nullptr) *lon = lastGpsLon;
  return true;
}

bool ct511n_get_time(char* iso, size_t isoSize) {
  if (!lockUart()) return false;
  char line[96];
  const bool got = queryLine("AT+CCLK?", "+CCLK:", line, sizeof(line), 3000);
  unlockUart();
  if (!got) return false;
  // Format: +CCLK: "YY/MM/DD,HH:MM:SS+tz" where the time is UTC and +tz is the
  // timezone in quarter-hours (+32 = +8h = Beijing). Apply the offset so the
  // telemetry timestamp is the correct local time (otherwise it is 8 h in the
  // past and the command centre treats it as stale).
  const char* p = strchr(line, '"');
  if (p == nullptr) return false;
  ++p;
  int yy, mo, dd, hh, mi, ss;
  if (sscanf(p, "%d/%d/%d,%d:%d:%d", &yy, &mo, &dd, &hh, &mi, &ss) != 6) {
    return false;
  }
  int tzQuarter = 32;  // default +8h
  const char* tzp = strchr(p, '+');
  if (tzp == nullptr) tzp = strchr(p, '-');
  if (tzp != nullptr) tzQuarter = atoi(tzp);

  // The CCLK time is UTC; apply the quarter-hour offset manually and handle the
  // hour/day rollover (crude month/year clamp is fine for the demo).
  const int offsetMin = tzQuarter * 15;
  long totalMin = static_cast<long>(hh) * 60 + mi + offsetMin;
  long dayShift = 0;
  while (totalMin < 0) { totalMin += 24 * 60; --dayShift; }
  while (totalMin >= 24 * 60) { totalMin -= 24 * 60; ++dayShift; }
  const int nh = static_cast<int>(totalMin / 60);
  const int nm = static_cast<int>(totalMin % 60);
  int nd = dd + static_cast<int>(dayShift);
  int nMo = mo, nYy = yy;
  if (nd < 1) { nd = 1; }
  if (nd > 31) { nd = 1; ++nMo; if (nMo > 12) { nMo = 1; ++nYy; } }
  snprintf(iso, isoSize, "20%02d-%02d-%02dT%02d:%02d:%02d+08:00",
           nYy, nMo, nd, nh, nm, ss);
  return true;
}

bool ct511n_publish(const char* topic, const char* payload) {
  // The module passes AT+MPUB message bytes verbatim, so inner quotes must be
  // escaped as \" for the command line; the backend normalizes them back.
  String escaped;
  for (const char* p = payload; *p != '\0'; ++p) {
    if (*p == '"') escaped += "\\\"";
    else escaped += *p;
  }
  char cmd[400];
  snprintf(cmd, sizeof(cmd), "AT+MPUB=\"%s\",0,0,\"%s\"", topic, escaped.c_str());
  return ct511n_send_at(cmd, 5000);
}

bool ct511n_mqtt_connect(const char* host, uint16_t port,
                         const char* clientId, const char* user, const char* pass) {
  // Reset any stale MQTT/IP state first: if a previous connection is still
  // "open" the module answers ERROR 902 to NETOPEN. These two best-effort
  // clears may themselves error ("Already disconnect") — ignore that.
  ct511n_send_at("AT+MDISCONNECT", 2000);
  ct511n_send_at("AT+MIPCLOSE", 2000);
  // Configure the APN (an empty/wrong APN makes NETOPEN fail with 902 even when
  // the module is registered on LTE).
  if (CT511N_APN[0] != '\0') {
    char apnCmd[80];
    snprintf(apnCmd, sizeof(apnCmd), "AT+QICSGP=1,1,\"%s\",\"\",\"\"", CT511N_APN);
    ct511n_send_at(apnCmd, 3000);
  }
  if (!ct511n_send_at("AT+NETOPEN", 8000)) {
    // NETOPEN -> ERROR 902 usually means the 4G radio lost its data registration
    // (the module can sleep). Log the network state, bounce the radio (CFUN
    // off/on) and retry once.
    Serial.println("[CT511N] NETOPEN failed; checking network and bouncing radio.");
    ct511n_send_at("AT+CSQ", 3000);
    ct511n_send_at("AT+CEREG?", 3000);
    ct511n_send_at("AT+CFUN=0", 3000);
    delay(1500);
    ct511n_send_at("AT+CFUN=1", 5000);
    delay(3000);
    ct511n_send_at("AT+CSQ", 3000);
    ct511n_send_at("AT+CEREG?", 3000);
    if (!ct511n_send_at("AT+NETOPEN", 8000)) return false;
  }
  char cmd[200];
  snprintf(cmd, sizeof(cmd),
           "AT+MCONFIG=\"%s\",\"%s\",\"%s\",0,0,0,\"1883\",\"2024\"",
           clientId, user, pass);
  if (!ct511n_send_at(cmd, 5000)) return false;
  snprintf(cmd, sizeof(cmd), "AT+MIPSTART=\"%s\",%u,3", host, port);
  if (!ct511n_send_at(cmd, 10000)) return false;
  if (!ct511n_send_at("AT+MCONNECT=0,60", 10000)) return false;
  Serial.println("[CT511N] 4G MQTT connected.");
  return true;
}
