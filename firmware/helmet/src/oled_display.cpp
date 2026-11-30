#include "oled_display.h"

#include <Arduino.h>
#include <U8g2lib.h>
#include <time.h>

#include "config.h"
#include "hanzi_bitmaps.h"  // 12x12 CJK bitmaps generated from msyh.ttc
#include "helmet_network.h"
#include "mqtt_client.h"
#include "mqtt_secrets.h"

namespace {
// Software I2C on the two dedicated GPIOs; never shares the BH1750/MPU buses.
U8G2_SSD1306_128X64_NONAME_F_SW_I2C u8g2(U8G2_R0, PIN_OLED_SCL, PIN_OLED_SDA,
                                          U8X8_PIN_NONE);

unsigned long lastUpdateMs = 0;

// UTF-8 strings for the strings we can render (looked up in kHanzi).
const char kTitle[] = "\xE7\x82\xAC\xE8\x88\xAA\xE6\x95\x91\xE6\x8F\xB4";  // 炬航救援
const char kNormal[] = "\xE6\xAD\xA3\xE5\xB8\xB8";                       // 正常
const char kSos[] = "\xE6\xB1\x82\xE6\x95\x91\xE4\xB8\xAD";               // 求救中
const char kFall[] = "\xE8\xB7\x8C\xE5\x80\x92\xE9\xA2\x84\xE8\xAD\xA6";  // 跌倒预警
const char kObstacle[] = "\xE9\x9A\x9C\xE7\xA2\x8D\xE9\xA2\x84\xE8\xAD\xA6";  // 障碍预警
const char kOnline[] = "\xE5\x9C\xA8\xE7\xBA\xBF";                       // 在线
const char kOffline[] = "\xE7\xA6\xBB\xE7\xBA\xBF";                      // 离线

const char* statusHanzi(const char* statusText) {
  if (statusText != nullptr) {
    if (strcmp(statusText, "SOS!") == 0) return kSos;
    if (strcmp(statusText, "FALL/HEAD") == 0) return kFall;
    if (strcmp(statusText, "OBSTACLE") == 0) return kObstacle;
  }
  return kNormal;
}

// Draws a UTF-8 CJK string using the 12x12 bitmap table (drawXBM).
void drawHanzi(u8g2_uint_t x, u8g2_uint_t y, const char* text) {
  while (text != nullptr && *text != '\0') {
    if ((*text & 0x80) == 0) {  // skip stray ASCII
      ++text;
      continue;
    }
    bool found = false;
    for (int i = 0; i < kHanziCount; ++i) {
      if (memcmp(text, kHanzi[i].utf8, 3) == 0) {
        u8g2.drawXBM(x, y, kHanzi[i].width, kHanzi[i].height, kHanzi[i].data);
        x += kHanzi[i].width;
        found = true;
        break;
      }
    }
    text += 3;
  }
}
}  // namespace

void oled_init() {
  u8g2.begin();
  u8g2.clearBuffer();
  drawHanzi(2, 1, kTitle);
  u8g2.setFont(u8g2_font_6x13_tf);
  u8g2.drawStr(4, 32, "BOOTING...");
  u8g2.sendBuffer();
  Serial.printf("[OLED] SSD1306 ready (SCL=GPIO%d SDA=GPIO%d).\n",
                PIN_OLED_SCL, PIN_OLED_SDA);
}

void oled_update(const char* statusText) {
  // Throttle to ~5 Hz so the software-I2C doesn't eat into the 50 Hz fall task.
  if (millis() - lastUpdateMs < 200) return;
  lastUpdateMs = millis();

  const bool wifi = isNetworkConnected();
  const bool mqtt = isMqttConnected();

  u8g2.clearBuffer();

  // ---- Top title bar (inverted): 炬航救援 + time. ----
  u8g2.setDrawColor(0);
  u8g2.drawBox(0, 0, 128, 23);
  u8g2.setDrawColor(1);
  drawHanzi(2, 2, kTitle);
  u8g2.setFont(u8g2_font_6x10_tf);
  const time_t now = time(nullptr);
  tm localTime{};
  localtime_r(&now, &localTime);
  if (localTime.tm_year + 1900 >= 2024) {
    char timeBuf[10];
    snprintf(timeBuf, sizeof(timeBuf), "%02d:%02d", localTime.tm_hour, localTime.tm_min);
    u8g2.drawStr(128 - u8g2.getStrWidth(timeBuf) - 3, 14, timeBuf);
  }
  u8g2.drawHLine(0, 24, 128);

  // ---- Link: dot (filled = MQTT) + MQTT+WIFI 在线/离线. ----
  u8g2.setFont(u8g2_font_6x13_tf);
  const char* linkText = mqtt ? "MQTT+WIFI" : (wifi ? "WIFI" : "OFFLINE");
  u8g2.drawCircle(7, 34, 3, U8G2_DRAW_ALL);
  if (mqtt) {
    u8g2.setDrawColor(0);
    u8g2.drawDisc(7, 34, 2, U8G2_DRAW_ALL);
    u8g2.setDrawColor(1);
  }
  u8g2.drawStr(14, 37, linkText);
  drawHanzi(14 + u8g2.getStrWidth(linkText) + 2, 19,
            (mqtt || wifi) ? kOnline : kOffline);

  // ---- Device status (18x18 Chinese) + device id on the same row. ----
  drawHanzi(2, 45, statusHanzi(statusText));
  u8g2.setFont(u8g2_font_6x10_tf);
  u8g2.drawStr(128 - u8g2.getStrWidth(MQTT_DEVICE_ID) - 2, 60, MQTT_DEVICE_ID);

  u8g2.sendBuffer();
}
