// Ported from wakeword-demo/main/rescue_event.c. The esp_http_client POST is
// replaced by the main firmware's postRelayJson(); Wi-Fi ownership stays with
// helmet_network.
#include "rescue_event.h"

#include <Arduino.h>
#include <string.h>

#include "cloud_relay.h"
#include "esp_log.h"
#include "helmet_network.h"

#define DEVICE_ID "helmet_01"

static const char *TAG = "rescue_event";

bool rescue_event_report(const char *type) {
    if (!isNetworkConnected()) {
        ESP_LOGW(TAG, "Rescue event skipped: Wi-Fi is still connecting.");
        return false;
    }

    // Posted to the Spring Boot backend's POST /api/events (RescueEventCreateRequest:
    // deviceId, type, severity, summary, latitude, longitude). Latitude/longitude are
    // placeholders until the GPS module is wired; severity/summary differ per type.
    const bool isDistress = (type != nullptr && strcmp(type, "distress") == 0);
    const char *severity = isDistress ? "critical" : "medium";
    const char *summary = isDistress ? "队员发出紧急求援" : "队员上报发现情况";
    const String body =
        String("{\"deviceId\":\"") + DEVICE_ID + "\",\"type\":\"" + type
        + "\",\"severity\":\"" + severity + "\",\"summary\":\"" + summary
        + "\",\"latitude\":0,\"longitude\":0}";

    String response;
    int statusCode = -1;
    if (!postRelayJson("/api/events", body, response, statusCode)) {
        ESP_LOGE(TAG, "Event report transport failed.");
        return false;
    }
    if (statusCode != 200 && statusCode != 201) {
        ESP_LOGE(TAG, "Event report failed: http=%d", statusCode);
        return false;
    }
    ESP_LOGI(TAG, "Rescue event reported: %s", type);
    return true;
}
