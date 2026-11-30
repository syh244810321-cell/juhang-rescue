#include "mqtt_client.h"

#include <Arduino.h>
#include <ArduinoJson.h>
#include <PubSubClient.h>
#include <WiFi.h>
#include <time.h>

#include "ct511n.h"
#include "headlamp.h"
#include "helmet_network.h"
#include "mqtt_secrets.h"
#include "signal_strip.h"
#include "voice/voice_turn.h"
#include "navigation_target.h"

namespace {
constexpr unsigned long kReconnectIntervalMs = 5000;
// The command center declares a device offline after 90 seconds without a
// message.  GPS can legitimately take much longer than that indoors, so keep
// presence separate from location by refreshing the retained online status.
constexpr unsigned long kPresenceHeartbeatIntervalMs = 30000;
constexpr size_t kTopicSize = 96;
constexpr size_t kPayloadSize = 256;

WiFiClient wifiClient;
PubSubClient mqttClient(wifiClient);
unsigned long lastConnectAttemptMs = 0;
unsigned long lastPresenceHeartbeatMs = 0;
char sosTopic[kTopicSize];
char commandTopic[kTopicSize];
char ackTopic[kTopicSize];
char statusTopic[kTopicSize];
char dispatchTopic[kTopicSize];
char dispatchAckTopic[kTopicSize];
char guidanceTopic[kTopicSize];
char telemetryTopic[kTopicSize];
constexpr size_t kSpeechBuffer = 700;
char pendingSpeech[kSpeechBuffer];
char pendingAckTopic[kTopicSize];
char pendingAckRequestId[64];
bool hasPendingSpeech = false;
char latestDispatch[96] = "";

bool makeTimestamp(char* output, size_t outputSize) {
  const time_t now = time(nullptr);
  tm localTime{};
  localtime_r(&now, &localTime);
  if (localTime.tm_year + 1900 < 2024) return false;
  return strftime(output, outputSize, "%Y-%m-%dT%H:%M:%S+08:00", &localTime) > 0;
}

void publishStatus(const char* state) {
  char timestamp[32];
  JsonDocument document;
  document["state"] = state;
  document["navigationRequestId"] = navigation_request_id();
  document["navigationConfirmed"] = navigation_confirmed();
  if (makeTimestamp(timestamp, sizeof(timestamp))) document["timestamp"] = timestamp;
  char payload[kPayloadSize];
  serializeJson(document, payload, sizeof(payload));
  mqttClient.publish(statusTopic, payload, true);
}

void publishAck(const char* requestId, const char* command, const char* status,
                const char* error = nullptr) {
  char timestamp[32];
  if (!makeTimestamp(timestamp, sizeof(timestamp))) {
    Serial.println("MQTT ack skipped: waiting for NTP time sync.");
    return;
  }
  JsonDocument document;
  document["requestId"] = requestId;
  document["command"] = command;
  document["status"] = status;
  document["executedAt"] = timestamp;
  if (error != nullptr) document["error"] = error;
  char payload[kPayloadSize];
  serializeJson(document, payload, sizeof(payload));
  mqttClient.publish(ackTopic, payload);
}

void publishDispatchAck(const char* requestId, const char* status) {
  if (!mqttClient.connected()) {
    Serial.println("Dispatch ack skipped: MQTT not connected.");
    return;
  }
  char timestamp[32];
  if (!makeTimestamp(timestamp, sizeof(timestamp))) {
    Serial.println("Dispatch ack skipped: waiting for NTP time sync.");
    return;
  }
  char payload[200];
  snprintf(payload, sizeof(payload),
           "{\"requestId\":\"%s\",\"status\":\"%s\",\"executedAt\":\"%s\"}",
           requestId, status, timestamp);
  mqttClient.publish(dispatchAckTopic, payload);
}

void onMqttMessage(char* topic, uint8_t* payload, unsigned int length) {
  JsonDocument document;
  if (deserializeJson(document, payload, length)) {
    Serial.println("MQTT message rejected: invalid JSON.");
    return;
  }
  // Peer linkage: a partner device (helmet or vest) broadcast an SOS. The
  // topic is rescue/<kind>/<deviceId>/event/sos. Ignore our own events (the
  // normal SOS flow already handled them) and alert on anyone else's.
  const char kSosSuffix[] = "/event/sos";
  const size_t kSosSuffixLen = strlen(kSosSuffix);
  const size_t topicLen = strlen(topic);
  if (topicLen >= kSosSuffixLen &&
      strcmp(topic + topicLen - kSosSuffixLen, kSosSuffix) == 0) {
    char kind[16] = {0}, peerId[48] = {0};
    if (sscanf(topic, "rescue/%15[^/]/%47[^/]/event/sos", kind, peerId) == 2 &&
        strcmp(peerId, MQTT_DEVICE_ID) != 0) {
      Serial.printf("Linkage: peer SOS from %s (kind=%s).\n", peerId, kind);
      setSignalStripWarning(true);  // light up the partner's warning strip
      snprintf(pendingSpeech, sizeof(pendingSpeech),
               "检测到队友求救，请立即支援");
      pendingAckTopic[0] = '\0';  // no ACK for a peer event
      hasPendingSpeech = true;
    }
    return;
  }

  if (strcmp(topic, dispatchTopic) == 0) {
    const char* requestId = document["requestId"] | "";
    const char* title = document["title"] | "";
    if (requestId[0] == '\0') {
      Serial.println("MQTT dispatch rejected: missing requestId.");
      return;
    }
    Serial.printf("MQTT dispatch received: %s | %s\n", requestId, title);
    // Keep a compact copy for the helmet display as well as the voice prompt.
    // The title is capped to the small TFT's one-line task area on purpose.
    snprintf(latestDispatch, sizeof(latestDispatch), "%s",
             title[0] != '\0' ? title : "NEW TASK");
    snprintf(pendingSpeech, sizeof(pendingSpeech), "收到调度任务：%s",
             title[0] != '\0' ? title : "新任务");
    snprintf(pendingAckTopic, sizeof(pendingAckTopic), "%s", dispatchAckTopic);
    snprintf(pendingAckRequestId, sizeof(pendingAckRequestId), "%s", requestId);
    hasPendingSpeech = true;
    return;
  }
  if (strcmp(topic, guidanceTopic) == 0) {
    const char* text = document["text"] | "";
    if (text[0] == '\0') {
      Serial.println("MQTT guidance rejected: empty text.");
      return;
    }
    Serial.printf("MQTT guidance received: %s\n", text);
    snprintf(pendingSpeech, sizeof(pendingSpeech), "%s", text);
    pendingAckTopic[0] = '\0';  // guidance: backend tracks QUEUED/PUBLISHED
    hasPendingSpeech = true;
    return;
  }
  if (strcmp(topic, commandTopic) != 0) return;
  const char* requestId = document["requestId"] | "";
  const char* command = document["command"] | "";
  if (requestId[0] == '\0' || command[0] == '\0') {
    Serial.println("MQTT command rejected: missing requestId or command.");
    return;
  }
  if (strcmp(command, "NAVIGATE") == 0 || strcmp(command, "NAV_CANCEL") == 0) {
    const char* error = nullptr;
    const bool accepted = navigation_accept(document.as<JsonVariantConst>(), &error);
    publishAck(requestId, command, accepted ? "SUCCESS" : "FAILED", accepted ? nullptr : error);
  } else if (strcmp(command, "WARNING_LIGHT_ON") == 0) {
    setSignalStripWarning(true);
    publishAck(requestId, command, "SUCCESS");
  } else if (strcmp(command, "WARNING_LIGHT_OFF") == 0) {
    setSignalStripWarning(false);
    publishAck(requestId, command, "SUCCESS");
  } else if (strcmp(command, "HEADLAMP_ON") == 0) {
    // Sticky ForceOn so the main loop's Auto (light-sensor) logic does not
    // override the command center's explicit on.
    setHeadlampMode(HeadlampMode::ForceOn);
    publishAck(requestId, command, "SUCCESS");
  } else if (strcmp(command, "HEADLAMP_OFF") == 0) {
    setHeadlampMode(HeadlampMode::ForceOff);
    publishAck(requestId, command, "SUCCESS");
  } else if (strcmp(command, "HEADLAMP_AUTO") == 0) {
    setHeadlampMode(HeadlampMode::Auto);
    publishAck(requestId, command, "SUCCESS");
  } else if (strcmp(command, "STATUS_REPORT") == 0) {
    publishStatus("online");
    publishAck(requestId, command, "SUCCESS");
  } else {
    publishAck(requestId, command, "FAILED", "unsupported_command");
  }
}

void connectMqtt() {
  lastConnectAttemptMs = millis();
  if (!isNetworkConnected()) return;
  char willPayload[kPayloadSize];
  JsonDocument document;
  document["state"] = "offline";
  document["reason"] = "unexpected_disconnect";
  serializeJson(document, willPayload, sizeof(willPayload));
  if (!mqttClient.connect(MQTT_DEVICE_ID, MQTT_USERNAME, MQTT_PASSWORD,
                          statusTopic, 1, true, willPayload)) {
    Serial.printf("MQTT connect failed, state=%d.\n", mqttClient.state());
    return;
  }
  mqttClient.subscribe(commandTopic, 1);
  mqttClient.subscribe(dispatchTopic, 1);
  mqttClient.subscribe(guidanceTopic, 1);
  // Peer linkage: listen for a partner device's SOS so the two helmets / the
  // vest alert each other (teacher's priority). Wildcard matches both
  // rescue/helmet/<id>/event/sos and rescue/vest/<id>/event/sos; our own
  // events are filtered in onMqttMessage.
  mqttClient.subscribe("rescue/+/+/event/sos", 1);
  publishStatus("online");
  lastPresenceHeartbeatMs = millis();
  Serial.printf("MQTT connected as %s.\n", MQTT_DEVICE_ID);
}

void maintainPresenceHeartbeat() {
  if (!mqttClient.connected() ||
      millis() - lastPresenceHeartbeatMs < kPresenceHeartbeatIntervalMs) {
    return;
  }
  // Do not make online presence depend on a valid outdoor GPS fix.  This is a
  // small retained MQTT packet every 30 seconds and keeps indoor/demo devices
  // correctly online without creating fake 0,0 track points.
  publishStatus("online");
  lastPresenceHeartbeatMs = millis();
}
}  // namespace

// Announces a queued dispatch/guidance through the speaker (cloud TTS) and only
// then acknowledges the dispatch. Called from the main loop so the MQTT
// callback never blocks on the (slow) TTS + playback.
void handlePendingSpeech() {
  if (!hasPendingSpeech) return;
  hasPendingSpeech = false;
  Serial.printf("Announcing: %s\n", pendingSpeech);
  const bool ok = speak_text_via_cloud(pendingSpeech);
  if (pendingAckTopic[0] != '\0') {
    publishDispatchAck(pendingAckRequestId, ok ? "SUCCESS" : "FAILED");
  }
  pendingAckTopic[0] = '\0';
}

void queueDispatch(const char* requestId, const char* title) {
  snprintf(pendingSpeech, sizeof(pendingSpeech), "收到调度任务：%s",
           (title != nullptr && title[0] != '\0') ? title : "新任务");
  snprintf(pendingAckTopic, sizeof(pendingAckTopic), "%s", dispatchAckTopic);
  snprintf(pendingAckRequestId, sizeof(pendingAckRequestId), "%s", requestId);
  hasPendingSpeech = true;
}

void queueGuidance(const char* text) {
  snprintf(pendingSpeech, sizeof(pendingSpeech), "%s",
           text != nullptr ? text : "");
  pendingAckTopic[0] = '\0';  // guidance: backend tracks QUEUED/PUBLISHED
  hasPendingSpeech = true;
}

void initMqttClient() {
  navigation_init();
  snprintf(sosTopic, sizeof(sosTopic), "rescue/helmet/%s/event/sos", MQTT_DEVICE_ID);
  snprintf(commandTopic, sizeof(commandTopic), "rescue/helmet/%s/command", MQTT_DEVICE_ID);
  snprintf(ackTopic, sizeof(ackTopic), "rescue/helmet/%s/ack", MQTT_DEVICE_ID);
  snprintf(statusTopic, sizeof(statusTopic), "rescue/helmet/%s/status", MQTT_DEVICE_ID);
  snprintf(dispatchTopic, sizeof(dispatchTopic), "rescue/helmet/%s/dispatch", MQTT_DEVICE_ID);
  snprintf(dispatchAckTopic, sizeof(dispatchAckTopic), "rescue/helmet/%s/dispatch/ack", MQTT_DEVICE_ID);
  snprintf(guidanceTopic, sizeof(guidanceTopic), "rescue/helmet/%s/guidance", MQTT_DEVICE_ID);
  snprintf(telemetryTopic, sizeof(telemetryTopic), "rescue/helmet/%s/telemetry", MQTT_DEVICE_ID);
  configTime(8 * 3600, 0, "ntp.aliyun.com", "pool.ntp.org");
  mqttClient.setServer(MQTT_BROKER_HOST, MQTT_BROKER_PORT);
  // Dispatch tasks carry a title/details JSON (details up to 500 chars), so the
  // default 128B / previous 512B buffers would silently drop them.
  mqttClient.setBufferSize(4096);
  // A phone hotspot can provide Wi-Fi before it has a route to the broker.
  // The PubSubClient default socket wait is long enough to make the UI appear
  // frozen.  Keep failed background attempts to at most one second; the
  // 5-second retry cadence below still makes a healthy broker connect quickly.
  wifiClient.setTimeout(1000);
  mqttClient.setSocketTimeout(1);
  // Cloud-TTS announcements block the main loop for several seconds; the default
  // keepalive (~15s) lets the broker drop the connection and fire the offline LWT
  // during playback, showing a brief "offline" blip on the command center.
  mqttClient.setKeepAlive(60);
  mqttClient.setCallback(onMqttMessage);
}

void updateMqttClient() {
  // PubSubClient can otherwise keep reporting its old TCP socket as connected
  // for a while after a phone hotspot drops.  Tear it down immediately so the
  // normal 5-second reconnect path starts once Wi-Fi returns.
  if (!isNetworkConnected()) {
    if (mqttClient.connected()) {
      mqttClient.disconnect();
      wifiClient.stop();
    }
    return;
  }
  if (mqttClient.connected()) {
    if (!mqttClient.loop()) {
      mqttClient.disconnect();
      wifiClient.stop();
      return;
    }
    maintainPresenceHeartbeat();
    return;
  }
  if (millis() - lastConnectAttemptMs >= kReconnectIntervalMs) connectMqtt();
}

bool isMqttConnected() { return mqttClient.connected(); }

const char* latestDispatchTitle() { return latestDispatch; }

bool hasDispatchTask() { return latestDispatch[0] != '\0'; }

void publishMqttSos(const char* source) {
  if (!mqttClient.connected()) {
    Serial.println("SOS publish skipped: MQTT not connected.");
    return;
  }
  char eventId[48];
  snprintf(eventId, sizeof(eventId), "%s-%lu", MQTT_DEVICE_ID, millis());
  char ts[32];
  if (!makeTimestamp(ts, sizeof(ts))) {
    strcpy(ts, "1970-01-01T00:00:00+08:00");
  }
  // SosEventRequest on the backend requires deviceId (NOT NULL) + eventId +
  // timestamp + source; without deviceId it fails the topic-deviceId check and
  // the event is silently dropped.
  char payload[220];
  snprintf(payload, sizeof(payload),
           "{\"deviceId\":\"%s\",\"eventId\":\"%s\",\"timestamp\":\"%s\",\"source\":\"%s\"}",
           MQTT_DEVICE_ID, eventId, ts, source);
  mqttClient.publish(sosTopic, payload);
}

// Tells the backend an active SOS was cancelled on the device (2-s button
// hold). The backend resolves the device's OPEN SOS event.
void publishSosResolve() {
  if (!mqttClient.connected()) return;
  char payload[80];
  snprintf(payload, sizeof(payload),
           "{\"deviceId\":\"%s\",\"status\":\"RESOLVED\"}", MQTT_DEVICE_ID);
  mqttClient.publish("rescue/helmet/helmet_01/event/sos/resolve", payload);
}

// Publishes a telemetry frame over Wi-Fi with the CT511N GPS fix (the module
// is kept for positioning only). Called from the main loop on an interval.
void publishTelemetry() {
  if (!mqttClient.connected()) return;
  char ts[32];
  if (!makeTimestamp(ts, sizeof(ts))) return;  // NTP not synced yet
  float lat = 0.0f, lon = 0.0f;
  const bool haveFix = ct511n_last_gps(&lat, &lon);
  Serial.printf("[GPS] wifi telemetry fix=%d lat=%.4f lon=%.4f\n",
                haveFix ? 1 : 0, lat, lon);
  // A missing GNSS fix used to be sent as 0,0. The backend accepts that as a
  // valid coordinate, which creates a false track point and can trigger map /
  // geofence behavior near the Gulf of Guinea. Keep the MQTT presence status
  // independent from positioning and only persist real positions.
  // 0,0 is the existing API's explicit NO-FIX sentinel, never a track point:
  // backend/map consumers filter it. It must not block other device telemetry.
  JsonDocument packet;
  packet["deviceId"] = MQTT_DEVICE_ID;
  packet["timestamp"] = ts;
  packet["latitude"] = haveFix ? lat : 0.0f;
  packet["longitude"] = haveFix ? lon : 0.0f;
  packet["heartRate"] = nullptr;
  packet["spo2"] = nullptr;
  packet["lightOn"] = isSignalStripActive();
  char payload[384];
  serializeJson(packet, payload, sizeof(payload));
  mqttClient.publish(telemetryTopic, payload);
}
