#pragma once

// Copy this file to mqtt_secrets.h. This file is ignored by Git.
// Current teammate deployment: MQTT/TCP, NOT the website's HTTPS port 8081.
// This is the existing plaintext device endpoint; it is not MQTT/TLS.
constexpr char MQTT_BROKER_HOST[] = "REPLACE_ME";
constexpr uint16_t MQTT_BROKER_PORT = 8087;
constexpr char MQTT_DEVICE_ID[] = "REPLACE_ME";
constexpr char MQTT_USERNAME[] = "REPLACE_ME";
constexpr char MQTT_PASSWORD[] = "REPLACE_ME";
