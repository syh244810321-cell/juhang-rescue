#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// CT511N 4G+GPS module driven over Serial2 with AT commands. GNSS coordinates
// are uploaded by this module through 4G. Wi-Fi remains the path for SOS,
// commands, sensor data, dispatch and voice. The two links share the same MQTT
// broker, but use different client IDs.
//
// All Serial2 access is mutex-serialized: the background task and any debug
// serial command never interleave on the UART.

void ct511n_init();   // Serial2.begin + AT handshake + starts the GNSS engine

// Starts the 4G GNSS telemetry background task. It publishes coordinates only;
// it does not subscribe to commands or carry SOS/voice traffic.
bool ct511n_start_task(void);

// Sends one AT command and logs the module's response. Returns true if "OK" or
// "SUCCESS" appears in the reply within timeoutMs.
bool ct511n_send_at(const char* command, uint32_t timeoutMs);

// Runs the 4G MQTT connect sequence: reset state -> APN -> NETOPEN (with a
// radio-bounce retry on ERROR 902) -> MCONFIG -> MIPSTART -> MCONNECT.
bool ct511n_mqtt_connect(const char* host, uint16_t port,
                         const char* clientId, const char* user, const char* pass);

// Queries the module's current GPS fix. Returns true and sets *lat/*lon only on
// a valid fix (>= 1 satellite).
bool ct511n_get_gps(float* lat, float* lon);

// Returns the most recent valid GPS fix already read by ct511n_get_gps().
// This is non-blocking and is used by the display, so opening the location page
// never pauses the fall detector while the modem answers an AT command.
bool ct511n_last_gps(float* lat, float* lon);

// Queries the module's network time (AT+CCLK) and writes it as
// "YYYY-MM-DDTHH:MM:SS+08:00" into iso. Returns false if no time yet.
bool ct511n_get_time(char* iso, size_t isoSize);

// Publishes an MQTT message. `payload` is RAW JSON (inner quotes are escaped
// here for the AT command line). Returns true on +MPUB: SUCCESS.
bool ct511n_publish(const char* topic, const char* payload);
