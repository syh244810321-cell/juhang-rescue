#pragma once

// MQTT is independent from the voice relay. It carries only rescue events and
// commands; local safety behaviour continues if Wi-Fi or the broker is down.
void initMqttClient();
void updateMqttClient();
bool isMqttConnected();
// Latest dispatch title received from the command centre. An empty string
// means this helmet has not received a task in the current power cycle.
const char* latestDispatchTitle();
bool hasDispatchTask();
void publishMqttSos(const char* source);
// Notifies the backend that the active SOS was cancelled on the device.
void publishSosResolve();
// Publishes a telemetry frame (deviceId/timestamp/lat/lon/heartRate/spo2) over
// Wi-Fi. GPS fix comes from the CT511N module (positioning only). Call on an
// interval from the main loop.
void publishTelemetry();
// Speaks any queued dispatch/guidance through the speaker and then ACKs. Call
// from the main loop so the MQTT callback never blocks on TTS playback.
void handlePendingSpeech();
// Queue a dispatch/guidance announcement received over 4G (from the CT511N
// task); the main loop's handlePendingSpeech() speaks it and ACKs the dispatch.
void queueDispatch(const char* requestId, const char* title);
void queueGuidance(const char* text);
