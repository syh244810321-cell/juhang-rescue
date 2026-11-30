#pragma once

// SSD1306 OLED status screen (128x64, I2C, 4-pin) on the expansion board,
// driven with U8g2 software I2C on GPIO38(SCL)/GPIO39(SDA). Shows four lines:
// device id, Wi-Fi/MQTT link state, the current device status and the NTP time.
// Independent of the audio/light/sensor modules; safe to call from the loop.

void oled_init();

// Refreshes the screen. statusText is a short label like "NORMAL"/"SOS!" shown
// on line 3. Internally throttled to ~5 Hz so it never hogs the I2C pins.
void oled_update(const char* statusText);
