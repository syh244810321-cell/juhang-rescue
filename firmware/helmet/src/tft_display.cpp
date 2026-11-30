/**
 * 炬航头盔 - 屏幕驱动 + SquareLine 界面接入
 * LVGL 8.4 + Adafruit ST7789（240x320 原生，setRotation(1)=320x240 横屏）
 * UI 由 SquareLine Studio 生成，代码在 src/ui/，此处负责驱动 + 数据绑定。
 */
#include "tft_display.h"

#include <Adafruit_GFX.h>
#include <Adafruit_ST7789.h>
#include <SPI.h>
#include <esp_heap_caps.h>
#include <lvgl.h>
#include <time.h>

#include "ui/ui.h"   // ← SquareLine 导出的界面

#include "ct511n.h"
#include "headlamp.h"
#include "helmet_network.h"
#include "mqtt_client.h"
#include "online_map.h"
#include "navigation_target.h"

// LVGL 对象内存分配器：全走 PSRAM，避免占用内部 RAM 导致 WiFi PHY OOM 崩溃。
// 声明见 lv_conf.h。
void* lv_mem_psram_alloc(size_t size) { return heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT); }
void lv_mem_psram_free(void* p) { heap_caps_free(p); }
void* lv_mem_psram_realloc(void* p, size_t size) { return heap_caps_realloc(p, size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT); }

namespace {
constexpr int kTftSck = 38, kTftMosi = 39, kTftCs = 47, kTftDc = 5, kTftRst = 14, kTftBl = 18;
constexpr int kTouchSck = 8, kTouchMosi = 9, kTouchMiso = 10, kTouchCs = 21;
constexpr uint16_t kScreenW = 320, kScreenH = 240, kDrawRows = 24;
constexpr uint16_t kRawXMin = 250, kRawXMax = 3850, kRawYMin = 250, kRawYMax = 3850;
constexpr uint8_t kXptReadX = 0xD0, kXptReadY = 0x90, kXptReadZ1 = 0xB0, kXptReadZ2 = 0xC0;

Adafruit_ST7789 tft(kTftCs, kTftDc, kTftRst);
SPIClass touchSpi(HSPI);
lv_disp_draw_buf_t displayBuffer;
lv_color_t* drawBuffer = nullptr;
bool ready = false;
char currentStatus[16] = "NORMAL";
bool touchDown = false;
bool touchCandidate = false;
int16_t candidateX = 0, candidateY = 0;
int16_t lastTouchX = 0, lastTouchY = 0;
uint32_t candidateSinceMs = 0;
uint32_t lastTouchActiveMs = 0;

// Screen7 is intentionally kept out of SquareLine's generated files.  The
// export supplies only its page chrome; this compact vector layer supplies a
// schematic position layer, not a surveyed basemap or walking route.
lv_obj_t* offlineMapLayer = nullptr;
lv_obj_t* offlineMapMarker = nullptr;
lv_obj_t* offlineMapStatus = nullptr;
bool offlineMapOriginKnown = false;
float offlineMapOriginLat = 0.0f, offlineMapOriginLon = 0.0f;

const lv_point_t kMapMainRoad[] = {{-8, 143}, {36, 124}, {82, 106}, {130, 80}, {179, 65}, {236, 40}, {320, 17}};
const lv_point_t kMapCrossRoad[] = {{35, -8}, {62, 29}, {97, 61}, {126, 97}, {157, 130}, {185, 186}};
const lv_point_t kMapBranchA[] = {{-6, 55}, {43, 61}, {83, 71}, {120, 69}};
const lv_point_t kMapBranchB[] = {{205, -5}, {209, 34}, {221, 76}, {251, 112}, {318, 132}};
const lv_point_t kMapPath[] = {{18, 173}, {65, 145}, {107, 134}, {152, 145}, {201, 164}, {271, 178}};

/*
 * SquareLine 1.6.2 produced the UI tree for LVGL 8, but its image converter
 * wrote LVGL 9 indexed-image data.  The two formats are close enough to
 * compile after renaming the descriptor, but LVGL 8 cannot reliably draw the
 * exported indexed assets.  Expand only those indexed assets once into PSRAM
 * and feed LVGL 8 a native RGB565+A8 image instead.  This keeps the compact
 * original data in flash and leaves the application partition untouched.
 */
struct ImageCompatEntry {
  const lv_img_dsc_t* source = nullptr;
  lv_img_dsc_t converted{};
  uint8_t* pixels = nullptr;
};

constexpr size_t kImageCompatSlots = 20;
ImageCompatEntry imageCompat[kImageCompatSlots];

const lv_img_dsc_t* compatibleImage(const lv_img_dsc_t* source) {
  if (source == nullptr) return nullptr;
  const lv_img_cf_t cf = source->header.cf;
  if (cf != LV_IMG_CF_INDEXED_4BIT && cf != LV_IMG_CF_INDEXED_8BIT) return source;

  for (auto& entry : imageCompat) {
    if (entry.source == source) return entry.pixels ? &entry.converted : source;
  }

  ImageCompatEntry* entry = nullptr;
  for (auto& candidate : imageCompat) {
    if (candidate.source == nullptr) { entry = &candidate; break; }
  }
  if (entry == nullptr) return source;

  const uint32_t width = source->header.w;
  const uint32_t height = source->header.h;
  const uint32_t pixelCount = width * height;
  const uint32_t paletteBytes = (cf == LV_IMG_CF_INDEXED_4BIT) ? 64 : 1024;
  const uint32_t expected = paletteBytes + ((cf == LV_IMG_CF_INDEXED_4BIT) ? ((pixelCount + 1) / 2) : pixelCount);
  if (source->data == nullptr || source->data_size < expected) return source;

  uint8_t* expanded = static_cast<uint8_t*>(heap_caps_malloc(pixelCount * 3, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (expanded == nullptr) return source;

  const uint8_t* palette = source->data;
  const uint8_t* indexData = source->data + paletteBytes;
  uint8_t* colors = expanded;
  uint8_t* alpha = expanded + pixelCount * sizeof(lv_color_t);
  for (uint32_t i = 0; i < pixelCount; ++i) {
    const uint8_t index = (cf == LV_IMG_CF_INDEXED_4BIT)
        ? ((i & 1U) ? (indexData[i >> 1] & 0x0F) : (indexData[i >> 1] >> 4))
        : indexData[i];
    // SquareLine's LVGL 9 palette is RGBA; LVGL 8 RGB565A8 wants a native
    // little-endian RGB565 plane followed by a separate alpha plane.
    const uint8_t* rgba = palette + index * 4;
    const uint16_t rgb565 = static_cast<uint16_t>(((rgba[0] & 0xF8) << 8) |
                                                   ((rgba[1] & 0xFC) << 3) |
                                                   (rgba[2] >> 3));
    colors[i * 2] = static_cast<uint8_t>(rgb565);
    colors[i * 2 + 1] = static_cast<uint8_t>(rgb565 >> 8);
    alpha[i] = rgba[3];
  }

  entry->source = source;
  entry->pixels = expanded;
  entry->converted.header.cf = LV_IMG_CF_RGB565A8;
  entry->converted.header.w = width;
  entry->converted.header.h = height;
  entry->converted.data_size = pixelCount * 3;
  entry->converted.data = expanded;
  return &entry->converted;
}

void patchSquareLineImages() {
  // Screen 6: network settings.
  lv_imgbtn_set_src(ui_ImgButton6, LV_IMGBTN_STATE_RELEASED, nullptr, compatibleImage(&ui_img_2060570763), nullptr);
  lv_img_set_src(ui_Image16, compatibleImage(&ui_img_1630928100));
  lv_img_set_src(ui_Image15, compatibleImage(&ui_img_wifi_65px_png));
  // Screen 1: home.
  lv_img_set_src(ui_Image2, compatibleImage(&ui_img_841045758));
  lv_img_set_src(ui_WifiIcon, compatibleImage(&ui_img_wifi_png));
  lv_img_set_src(ui_Image1, compatibleImage(&ui_img_2126910898));
  lv_img_set_src(ui_MqttIcon1, compatibleImage(&ui_img_mqtt_png));
  lv_img_set_src(ui_Image3, compatibleImage(&ui_img_1652574779));
  lv_imgbtn_set_src(ui_ImgButton8, LV_IMGBTN_STATE_RELEASED, nullptr, compatibleImage(&ui_img_gps_png), nullptr);
  lv_img_set_src(ui_Image4, compatibleImage(&ui_img_1796521028));
  lv_img_set_src(ui_Image5, compatibleImage(&ui_img_371708225));
  lv_img_set_src(ui_Image8, compatibleImage(&ui_img_1630928100));
  // Screen 2: light settings.
  lv_img_set_src(ui_Image6, compatibleImage(&ui_img_1243730899));
  lv_imgbtn_set_src(ui_ImgButton2, LV_IMGBTN_STATE_RELEASED, nullptr, compatibleImage(&ui_img_2060570763), nullptr);
  lv_img_set_src(ui_Image7, compatibleImage(&ui_img_686880376));
  lv_img_set_src(ui_Image9, compatibleImage(&ui_img_476633005));
  lv_img_set_src(ui_Image11, compatibleImage(&ui_img_1630928100));
  // Screen 3/4/5/7.
  lv_img_set_src(ui_Image12, compatibleImage(&ui_img_1630928100));
  lv_imgbtn_set_src(ui_ImgButton3, LV_IMGBTN_STATE_RELEASED, nullptr, compatibleImage(&ui_img_2060570763), nullptr);
  lv_img_set_src(ui_Image13, compatibleImage(&ui_img_1500040976));
  lv_imgbtn_set_src(ui_GpsBack, LV_IMGBTN_STATE_RELEASED, nullptr, compatibleImage(&ui_img_2060570763), nullptr);
  lv_img_set_src(ui_Image17, compatibleImage(&ui_img_1630928100));
  lv_img_set_src(ui_Image10, compatibleImage(&ui_img_417419544));
  lv_img_set_src(ui_Image14, compatibleImage(&ui_img_emergency_sos_png));
  lv_imgbtn_set_src(ui_GpsBack2, LV_IMGBTN_STATE_RELEASED, nullptr, compatibleImage(&ui_img_2060570763), nullptr);
}

/* ---- XPT2046 触摸（独立第二条 SPI 总线，HSPI）---- */
uint16_t touchChannel(uint8_t command) {
  touchSpi.beginTransaction(SPISettings(1000000, MSBFIRST, SPI_MODE0));
  digitalWrite(kTouchCs, LOW);
  touchSpi.transfer(command);
  const uint16_t value = touchSpi.transfer16(0) >> 3;
  digitalWrite(kTouchCs, HIGH);
  touchSpi.endTransaction();
  return value;
}

bool readTouch(int16_t& x, int16_t& y) {
  // Read three samples and use the median.  A single noisy XPT2046 sample
  // must not turn a held finger into a fake release or a jump to (0,0).
  uint16_t rawXs[3]{};
  uint16_t rawYs[3]{};
  int valid = 0;
  for (int sample = 0; sample < 3; ++sample) {
    const uint16_t z1 = touchChannel(kXptReadZ1), z2 = touchChannel(kXptReadZ2);
    const int pressure = static_cast<int>(z1) + 4095 - static_cast<int>(z2);
    const int gap = abs(static_cast<int>(z2) - static_cast<int>(z1));
    const bool pressed = !(z1 < 100 || z1 >= 4090 || z2 > 4000 ||
                           (gap < 100 && pressure < 300));
    if (!pressed) continue;
    rawXs[valid] = touchChannel(kXptReadX);
    rawYs[valid] = touchChannel(kXptReadY);
    ++valid;
  }
  if (valid < 2) return false;
  for (int i = 0; i < valid - 1; ++i) {
    for (int j = i + 1; j < valid; ++j) {
      if (rawXs[j] < rawXs[i]) { const uint16_t t = rawXs[i]; rawXs[i] = rawXs[j]; rawXs[j] = t; }
      if (rawYs[j] < rawYs[i]) { const uint16_t t = rawYs[i]; rawYs[i] = rawYs[j]; rawYs[j] = t; }
    }
  }
  const uint16_t rawX = rawXs[valid / 2], rawY = rawYs[valid / 2];
  // Y 轴映射要和直绘版一致（小 rawX → 屏幕底部），否则点击落在顶部
  x = constrain(map(rawY, kRawYMin, kRawYMax, kScreenW - 1, 0), 0, kScreenW - 1);
  y = constrain(map(rawX, kRawXMin, kRawXMax, kScreenH - 1, 0), 0, kScreenH - 1);
  return true;
}

/*
 * LVGL 触摸输入：XPT2046 连在较长杜邦线时会产生短促的松手抖动。
 * 先确认 25ms 的稳定接触，松手连续 90ms 才释放，避免单击被拆成多个
 * 不完整事件；坐标仍沿用已经标定过的映射。
 */
void touchRead(lv_indev_drv_t*, lv_indev_data_t* data) {
  int16_t x = 0, y = 0;
  const uint32_t now = millis();

  if (readTouch(x, y)) {
    lastTouchActiveMs = now;
    lastTouchX = x;
    lastTouchY = y;
    if (!touchDown) {
      if (!touchCandidate || abs(x - candidateX) > 24 || abs(y - candidateY) > 24) {
        touchCandidate = true;
        candidateX = x;
        candidateY = y;
        candidateSinceMs = now;
      } else if (now - candidateSinceMs >= 25) {
        touchCandidate = false;
        touchDown = true;
      }
    }
  } else {
    if (touchDown && now - lastTouchActiveMs >= 90) touchDown = false;
    if (touchCandidate && now - lastTouchActiveMs >= 90) touchCandidate = false;
  }

  data->state = touchDown ? LV_INDEV_STATE_PR : LV_INDEV_STATE_REL;
  // Keep the last valid coordinate during a short noisy sample gap.  The
  // previous code returned the local zero-initialized x/y in that case, which
  // made every drag jump to the top-left corner and frequently lost taps.
  data->point.x = touchDown ? lastTouchX : candidateX;
  data->point.y = touchDown ? lastTouchY : candidateY;
}

/* ---- 刷屏（LV_COLOR_16_SWAP=1，直推不换字节）---- */
void flushDisplay(lv_disp_drv_t* driver, const lv_area_t* area, lv_color_t* colors) {
  const uint32_t count = static_cast<uint32_t>(area->x2 - area->x1 + 1) * (area->y2 - area->y1 + 1);
  tft.startWrite();
  tft.setAddrWindow(area->x1, area->y1, area->x2 - area->x1 + 1, area->y2 - area->y1 + 1);
  tft.writePixels(reinterpret_cast<uint16_t*>(colors), count, /*swap=*/true, /*alpha=*/false);
  tft.endWrite();
  lv_disp_flush_ready(driver);
}

/* ---- 状态文本映射（与 main.cpp 的 oledStatusText 一致）---- */
const char* statusChinese() {
  if (strcmp(currentStatus, "SOS!") == 0) return "求救中";
  if (strcmp(currentStatus, "FALL/HEAD") == 0) return "跌倒预警";
  if (strcmp(currentStatus, "OBSTACLE") == 0) return "障碍预警";
  return "正常";
}
bool alertActive() { return strcmp(currentStatus, "NORMAL") != 0; }

/* ================= SquareLine 控件数据更新 ================= */

void setLabelTextIfChanged(lv_obj_t* label, const char* text) {
  if (label == nullptr || text == nullptr) return;
  const char* current = lv_label_get_text(label);
  if (current == nullptr || strcmp(current, text) != 0) lv_label_set_text(label, text);
}

void updateStatusLabel() {
  if (ui_StatusValue == nullptr) return;
  const char* text = statusChinese();
  static char lastText[16] = "";
  static bool lastAlert = false;
  const bool alert = alertActive();
  if (strcmp(lastText, text) != 0) {
    setLabelTextIfChanged(ui_StatusValue, text);
    strncpy(lastText, text, sizeof(lastText) - 1);
    lastText[sizeof(lastText) - 1] = '\0';
  }
  if (alert != lastAlert) {
    lv_obj_set_style_text_color(ui_StatusValue, lv_color_hex(alert ? 0xE94560 : 0x22C55E), 0);
    lastAlert = alert;
  }
}

void updateNetLabels() {
  const bool wifi = isNetworkConnected(), mqtt = isMqttConnected();
  static int lastWifi = -1, lastMqtt = -1;
  if (lastWifi != static_cast<int>(wifi) && ui_GpsCoord5) {
    setLabelTextIfChanged(ui_GpsCoord5, wifi ? "在线" : "离线");
    lv_obj_set_style_text_color(ui_GpsCoord5, lv_color_hex(wifi ? 0x2BF655 : 0xF70F0F), 0);
    lastWifi = wifi;
  }
  if (lastMqtt != static_cast<int>(mqtt) && ui_GpsCoord3) {
    setLabelTextIfChanged(ui_GpsCoord3, mqtt ? "在线" : "离线");
    lv_obj_set_style_text_color(ui_GpsCoord3, lv_color_hex(mqtt ? 0x2BF655 : 0xF70F0F), 0);
    lastMqtt = mqtt;
  }
}

void updateTimeLabels() {
  const uint32_t now = millis();
  // Never query the 4G modem from the LVGL loop.  configTime() starts the
  // non-blocking SNTP sync when Wi-Fi comes up; once a valid epoch is present,
  // localtime_r gives the actual China Standard Time.  Before first sync, keep
  // the old uptime fallback so the display remains alive instead of blocking.
  const time_t epoch = time(nullptr);
  int H = 0, M = 0, S = 0;
  if (epoch >= 1704067200) {
    tm local{};
    localtime_r(&epoch, &local);
    H = local.tm_hour;
    M = local.tm_min;
    S = local.tm_sec;
  } else {
    const uint32_t elapsedSeconds = now / 1000;
    H = (elapsedSeconds / 3600) % 24;
    M = (elapsedSeconds / 60) % 60;
    S = elapsedSeconds % 60;
  }
  if (ui_hour) { char b[8]; snprintf(b, sizeof(b), "%02d:%02d", H, M); setLabelTextIfChanged(ui_hour, b); }
  if (ui_minute) { char b[8]; snprintf(b, sizeof(b), ":%02d", S); setLabelTextIfChanged(ui_minute, b); }
}

void updateGpsLabels() {
  float lat = 0, lon = 0;
  const bool fixed = ct511n_last_gps(&lat, &lon);
  if (ui_GpsValue) {
    static int lastFixed = -1;
    if (lastFixed != static_cast<int>(fixed)) {
      setLabelTextIfChanged(ui_GpsValue, fixed ? "已定位" : "定位中");
      lv_obj_set_style_text_color(ui_GpsValue, lv_color_hex(fixed ? 0x22C55E : 0xD99000), 0);
      lastFixed = fixed;
    }
  }
  if (ui_GpsCoord) {
    char b[48];
    snprintf(b, sizeof(b), fixed ? "经度 %.5f  纬度 %.5f" : "等待空旷处", lon, lat);
    setLabelTextIfChanged(ui_GpsCoord, b);
  }
}

/* GPS 速度曲线：相邻两次经纬度算速度，每秒喂一个点 */
void updateGpsChart() {
  if (ui_GPSChart == nullptr) return;
  static uint32_t lastMs = 0;
  if (millis() - lastMs < 1000) return;
  lastMs = millis();
  float lat = 0, lon = 0;
  if (!ct511n_last_gps(&lat, &lon)) return;
  static float prevLat = 0, prevLon = 0;
  static uint32_t prevT = 0;
  float speed = 0;
  if (prevT != 0) {
    const float dlat = (lat - prevLat) * 111320.0f;
    const float dlon = (lon - prevLon) * 111320.0f * cos(lat * 3.14159f / 180.0f);
    const float dist = sqrtf(dlat * dlat + dlon * dlon);
    const float dt = (millis() - prevT) / 1000.0f;
    if (dt > 0) speed = dist / dt * 3.6f;   // m/s → km/h
  }
  prevLat = lat; prevLon = lon; prevT = millis();
  if (speed > 120) speed = 120;
  lv_chart_series_t* ser = lv_chart_get_series_next(ui_GPSChart, nullptr);
  if (ser) lv_chart_set_next_value(ui_GPSChart, ser, static_cast<lv_coord_t>(speed));
  lv_chart_refresh(ui_GPSChart);
}

/* ---- 离线地图：矢量底图 + 最近一次 GNSS 定位 ---- */
void addMapRoad(lv_obj_t* parent, const lv_point_t* points, uint16_t count,
                uint32_t color, uint8_t width) {
  lv_obj_t* road = lv_line_create(parent);
  lv_line_set_points(road, points, count);
  lv_obj_set_style_line_color(road, lv_color_hex(color), LV_PART_MAIN | LV_STATE_DEFAULT);
  lv_obj_set_style_line_width(road, width, LV_PART_MAIN | LV_STATE_DEFAULT);
  lv_obj_set_style_line_rounded(road, true, LV_PART_MAIN | LV_STATE_DEFAULT);
}

void addMapBlock(lv_obj_t* parent, lv_coord_t x, lv_coord_t y,
                 lv_coord_t w, lv_coord_t h, uint32_t color) {
  lv_obj_t* block = lv_obj_create(parent);
  lv_obj_set_pos(block, x, y);
  lv_obj_set_size(block, w, h);
  lv_obj_clear_flag(block, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_style_radius(block, 4, LV_PART_MAIN | LV_STATE_DEFAULT);
  lv_obj_set_style_border_width(block, 0, LV_PART_MAIN | LV_STATE_DEFAULT);
  lv_obj_set_style_bg_color(block, lv_color_hex(color), LV_PART_MAIN | LV_STATE_DEFAULT);
  lv_obj_set_style_bg_opa(block, LV_OPA_COVER, LV_PART_MAIN | LV_STATE_DEFAULT);
}

void buildOfflineMap() {
  if (ui_Screen7 == nullptr || offlineMapLayer != nullptr) return;
  offlineMapLayer = lv_obj_create(ui_Screen7);
  lv_obj_set_pos(offlineMapLayer, 4, 56);
  lv_obj_set_size(offlineMapLayer, 312, 178);
  lv_obj_clear_flag(offlineMapLayer, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_style_pad_all(offlineMapLayer, 0, LV_PART_MAIN | LV_STATE_DEFAULT);
  lv_obj_set_style_radius(offlineMapLayer, 7, LV_PART_MAIN | LV_STATE_DEFAULT);
  lv_obj_set_style_border_width(offlineMapLayer, 1, LV_PART_MAIN | LV_STATE_DEFAULT);
  lv_obj_set_style_border_color(offlineMapLayer, lv_color_hex(0xA9C7D8), LV_PART_MAIN | LV_STATE_DEFAULT);
  lv_obj_set_style_bg_color(offlineMapLayer, lv_color_hex(0xDCEFE0), LV_PART_MAIN | LV_STATE_DEFAULT);
  lv_obj_set_style_bg_opa(offlineMapLayer, LV_OPA_COVER, LV_PART_MAIN | LV_STATE_DEFAULT);

  // Building / terrain blocks are intentionally simple and cheap: no tiles,
  // no filesystem and no dynamic allocations beyond LVGL's object pool.
  addMapBlock(offlineMapLayer, 10, 12, 42, 27, 0xF5E6C8);
  addMapBlock(offlineMapLayer, 75, 12, 47, 31, 0xE8D7BD);
  addMapBlock(offlineMapLayer, 151, 13, 35, 28, 0xF5E6C8);
  addMapBlock(offlineMapLayer, 242, 15, 49, 32, 0xE8D7BD);
  addMapBlock(offlineMapLayer, 11, 85, 40, 34, 0xE8D7BD);
  addMapBlock(offlineMapLayer, 82, 95, 43, 27, 0xF5E6C8);
  addMapBlock(offlineMapLayer, 211, 89, 51, 30, 0xF5E6C8);
  addMapBlock(offlineMapLayer, 271, 132, 30, 28, 0xE8D7BD);
  addMapBlock(offlineMapLayer, 52, 145, 49, 22, 0xF5E6C8);

  addMapRoad(offlineMapLayer, kMapMainRoad, sizeof(kMapMainRoad) / sizeof(kMapMainRoad[0]), 0xFFFFFF, 9);
  addMapRoad(offlineMapLayer, kMapCrossRoad, sizeof(kMapCrossRoad) / sizeof(kMapCrossRoad[0]), 0xFFFFFF, 8);
  addMapRoad(offlineMapLayer, kMapBranchA, sizeof(kMapBranchA) / sizeof(kMapBranchA[0]), 0xFFFDF6, 5);
  addMapRoad(offlineMapLayer, kMapBranchB, sizeof(kMapBranchB) / sizeof(kMapBranchB[0]), 0xFFFDF6, 5);
  addMapRoad(offlineMapLayer, kMapPath, sizeof(kMapPath) / sizeof(kMapPath[0]), 0x7AB8D4, 3);

  lv_obj_t* north = lv_label_create(offlineMapLayer);
  lv_obj_set_pos(north, 279, 7);
  lv_label_set_text(north, "北 ↑");
  lv_obj_set_style_text_color(north, lv_color_hex(0x31566D), LV_PART_MAIN | LV_STATE_DEFAULT);
  lv_obj_set_style_text_font(north, &ui_font_time_xxx, LV_PART_MAIN | LV_STATE_DEFAULT);

  offlineMapMarker = lv_obj_create(offlineMapLayer);
  lv_obj_set_size(offlineMapMarker, 18, 18);
  lv_obj_set_pos(offlineMapMarker, 147, 80);
  lv_obj_clear_flag(offlineMapMarker, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_style_radius(offlineMapMarker, LV_RADIUS_CIRCLE, LV_PART_MAIN | LV_STATE_DEFAULT);
  lv_obj_set_style_border_width(offlineMapMarker, 3, LV_PART_MAIN | LV_STATE_DEFAULT);
  lv_obj_set_style_border_color(offlineMapMarker, lv_color_hex(0xFFFFFF), LV_PART_MAIN | LV_STATE_DEFAULT);
  lv_obj_set_style_bg_color(offlineMapMarker, lv_color_hex(0xE94560), LV_PART_MAIN | LV_STATE_DEFAULT);
  lv_obj_set_style_bg_opa(offlineMapMarker, LV_OPA_COVER, LV_PART_MAIN | LV_STATE_DEFAULT);

  offlineMapStatus = lv_label_create(offlineMapLayer);
  lv_obj_set_pos(offlineMapStatus, 8, 140);
  lv_obj_set_width(offlineMapStatus, 296);
  lv_label_set_long_mode(offlineMapStatus, LV_LABEL_LONG_SCROLL_CIRCULAR);
  lv_label_set_text(offlineMapStatus, "位置示意 · 等待定位");
  lv_obj_set_style_text_color(offlineMapStatus, lv_color_hex(0x31566D), LV_PART_MAIN | LV_STATE_DEFAULT);
  lv_obj_set_style_text_font(offlineMapStatus, &ui_font_time_xxx, LV_PART_MAIN | LV_STATE_DEFAULT);
}

void updateOfflineMap() {
  if (offlineMapLayer == nullptr || offlineMapMarker == nullptr ||
      lv_scr_act() != ui_Screen7) return;
  float lat = 0, lon = 0;
  if (!ct511n_last_gps(&lat, &lon)) {
    if (offlineMapStatus) {
      char status[256]; navigation_summary(status, sizeof(status));
      lv_label_set_text(offlineMapStatus, status);
    }
    lv_obj_add_flag(offlineMapMarker, LV_OBJ_FLAG_HIDDEN);
    return;
  }
  lv_obj_clear_flag(offlineMapMarker, LV_OBJ_FLAG_HIDDEN);
  if (!offlineMapOriginKnown) {
    offlineMapOriginKnown = true;
    offlineMapOriginLat = lat;
    offlineMapOriginLon = lon;
  }
  // 约 1 px / 4 m；以首次有效定位为中心，避免无底图区域时坐标越界。
  const int x = constrain(156 + static_cast<int>((lon - offlineMapOriginLon) * 22500.0f), 12, 300);
  const int y = constrain(89 - static_cast<int>((lat - offlineMapOriginLat) * 27830.0f), 12, 148);
  lv_obj_set_pos(offlineMapMarker, x - 9, y - 9);
  if (offlineMapStatus) {
    char status[256];
    navigation_summary(status, sizeof(status));
    lv_label_set_text(offlineMapStatus, status);
  }
}

/* SOS：触发切到 Screen5，取消回 Screen1（触发逻辑在 main.cpp，与原来一致） */
bool sosScreenLoaded = false;
void handleSosScreen(bool sosActive) {
  if (sosActive && !sosScreenLoaded) {
    sosScreenLoaded = true;
    ui_Screen5_screen_init();
    lv_scr_load(ui_Screen5);
  } else if (!sosActive && sosScreenLoaded) {
    sosScreenLoaded = false;
    ui_Screen1_screen_init();
    lv_scr_load(ui_Screen1);
  }
}
}  // namespace

/* ============ 导航事件（SquareLine 重导会丢事件，统一在 ui_init 后重挂）============ */
static void nav_scr2(lv_event_t*) { lv_scr_load(ui_Screen2); }
static void nav_scr3(lv_event_t*) { lv_scr_load(ui_Screen3); }
static void nav_scr4(lv_event_t*) { lv_scr_load(ui_Screen4); }
static void nav_scr7(lv_event_t*) { lv_scr_load(ui_Screen7); }
static void resetNetworkPage();
static void nav_scr6(lv_event_t*) { resetNetworkPage(); lv_scr_load(ui_Screen6); }
static void nav_home(lv_event_t*) { lv_scr_load(ui_Screen1); }

/*
 * Do not use the 200x200 source-image objects as hit targets.  SquareLine
 * scales their pixels down visually, but their object bounds still overlap.
 * Four transparent, fixed zones keep every home action easy to hit and avoid
 * transparent image pixels swallowing a touch.
 */
static void addHomeTapZone(lv_coord_t x, lv_event_cb_t callback) {
  lv_obj_t* zone = lv_btn_create(ui_Screen1);
  // Include the visible icon, its text label, and the natural finger landing
  // area immediately above it.  The status cards end above this strip.
  lv_obj_set_size(zone, 80, 108);
  lv_obj_set_pos(zone, x, 128);
  lv_obj_clear_flag(zone, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_style_bg_opa(zone, LV_OPA_TRANSP, LV_PART_MAIN | LV_STATE_DEFAULT);
  lv_obj_set_style_border_width(zone, 0, LV_PART_MAIN | LV_STATE_DEFAULT);
  // A gentle pressed tint confirms the touch without moving the layout.
  lv_obj_set_style_bg_color(zone, lv_color_hex(0x0A71D1), LV_PART_MAIN | LV_STATE_PRESSED);
  lv_obj_set_style_bg_opa(zone, 38, LV_PART_MAIN | LV_STATE_PRESSED);
  lv_obj_add_event_cb(zone, callback, LV_EVENT_CLICKED, nullptr);
}

static void hookNavigation() {
  // 首页四个导航：80x108px、彼此不重叠，覆盖图标和文字而不遮挡状态卡。
  addHomeTapZone(0, nav_scr2);
  addHomeTapZone(80, nav_scr4);
  addHomeTapZone(160, nav_scr3);
  addHomeTapZone(240, nav_scr6);
  // SquareLine's Screen4 "打开" button leads to the new offline-map page.
  // Keep this hook outside generated ui_Screen4.c so later UI exports are safe.
  lv_obj_add_event_cb(ui_Button1, nav_scr7, LV_EVENT_CLICKED, nullptr);
  // 各子页返回
  lv_obj_add_event_cb(ui_ImgButton6, nav_home, LV_EVENT_CLICKED, nullptr);
  lv_obj_add_event_cb(ui_ImgButton2, nav_home, LV_EVENT_CLICKED, nullptr);
  lv_obj_add_event_cb(ui_ImgButton3, nav_home, LV_EVENT_CLICKED, nullptr);
  lv_obj_add_event_cb(ui_GpsBack, nav_home, LV_EVENT_CLICKED, nullptr);
  lv_obj_add_event_cb(ui_GpsBack2, nav_scr4, LV_EVENT_CLICKED, nullptr);
}

/* ============ 设置页/网络页控制事件 ============ */
static void onBrightnessSlider(lv_event_t* e) {
  const int32_t v = lv_slider_get_value(lv_event_get_target(e));
  const uint8_t duty = static_cast<uint8_t>(32 + (223UL * v) / 100UL);
  ledcWrite(18, duty);   // 背光 GPIO18
}
static void onHeadlampSwitch(lv_event_t* e) {
  const bool on = lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED);
  setHeadlampMode(on ? HeadlampMode::ForceOn : HeadlampMode::ForceOff);
}
static void onAutoSwitch(lv_event_t* e) {
  const bool on = lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED);
  setHeadlampMode(on ? HeadlampMode::Auto : HeadlampMode::ForceOff);
}

/* ---- WiFi 扫描 / 连接 ---- */
enum class NetworkPageMode : uint8_t { WifiList, Password, Connected };
static NetworkPageMode networkPageMode = NetworkPageMode::WifiList;
static char selectedSsid[33] = "";
static bool updatingWifiRoller = false;
static bool wifiScanRequested = false;
static bool wifiListPopulated = false;

static void setKeyboardVisible(bool visible) {
  if (ui_Keyboard2 == nullptr) return;
  if (visible) {
    if (ui_TextArea3) lv_keyboard_set_textarea(ui_Keyboard2, ui_TextArea3);
    lv_obj_clear_flag(ui_Keyboard2, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_obj_add_flag(ui_Keyboard2, LV_OBJ_FLAG_HIDDEN);
  }
}

static void showWifiList() {
  networkPageMode = NetworkPageMode::WifiList;
  setKeyboardVisible(false);
  if (ui_Container2) lv_obj_add_flag(ui_Container2, LV_OBJ_FLAG_HIDDEN);
  if (ui_Container4) lv_obj_add_flag(ui_Container4, LV_OBJ_FLAG_HIDDEN);
  if (ui_Roller1) lv_obj_clear_flag(ui_Roller1, LV_OBJ_FLAG_HIDDEN);
}

static bool hasUsableWifiSelection() {
  return selectedSsid[0] != '\0' && strcmp(selectedSsid, "暂无热点") != 0;
}

static void showPasswordEntry(bool showKeyboard) {
  if (!hasUsableWifiSelection()) return;
  networkPageMode = NetworkPageMode::Password;
  if (ui_Label54) lv_label_set_text(ui_Label54, selectedSsid);
  if (ui_Label56) lv_label_set_text(ui_Label56, "连接");
  if (ui_Roller1) lv_obj_add_flag(ui_Roller1, LV_OBJ_FLAG_HIDDEN);
  if (ui_Container4) lv_obj_add_flag(ui_Container4, LV_OBJ_FLAG_HIDDEN);
  if (ui_Container2) lv_obj_clear_flag(ui_Container2, LV_OBJ_FLAG_HIDDEN);
  setKeyboardVisible(showKeyboard);
}

static void resetNetworkPage() {
  selectedSsid[0] = '\0';
  wifiScanRequested = false;
  wifiListPopulated = false;
  if (ui_TextArea3) lv_textarea_set_text(ui_TextArea3, "");
  showWifiList();
}

static void populateWifiRoller() {
  const size_t n = networkScanCount();
  if (ui_Roller1 == nullptr) return;
  updatingWifiRoller = true;
  if (n == 0) {
    lv_roller_set_options(ui_Roller1, "暂无热点", LV_ROLLER_MODE_NORMAL);
    selectedSsid[0] = '\0';
    updatingWifiRoller = false;
    return;
  }
  char buf[512] = "";
  size_t len = 0;
  for (size_t i = 0; i < n && i < 8 && len < sizeof(buf) - 1; ++i) {
    NetworkAccessPoint ap{};
    if (!networkScanGet(i, &ap)) continue;
    if (ap.ssid[0] == '\0') continue;
    len += snprintf(buf + len, sizeof(buf) - len, "%s%s", i ? "\n" : "", ap.ssid);
  }
  lv_roller_set_options(ui_Roller1, buf[0] ? buf : "暂无热点", LV_ROLLER_MODE_NORMAL);
  lv_roller_get_selected_str(ui_Roller1, selectedSsid, sizeof(selectedSsid));
  updatingWifiRoller = false;
}
static void onRollerChanged(lv_event_t*) {
  if (updatingWifiRoller) return;
  if (ui_Roller1 == nullptr) return;
  lv_roller_get_selected_str(ui_Roller1, selectedSsid, sizeof(selectedSsid));
  showPasswordEntry(true);
}
static void onRollerClicked(lv_event_t*) {
  if (updatingWifiRoller || ui_Roller1 == nullptr) return;
  lv_roller_get_selected_str(ui_Roller1, selectedSsid, sizeof(selectedSsid));
  showPasswordEntry(true);
}
static void onPasswordFocused(lv_event_t*) {
  if (networkPageMode == NetworkPageMode::Password) setKeyboardVisible(true);
}
static void onKeyboardDone(lv_event_t*) { setKeyboardVisible(false); }
static void onCancelClick(lv_event_t*) {
  networkCancelScreenProvisioning();
  showWifiList();
}
static void onConnectClick(lv_event_t*) {
  const char* pw = (ui_TextArea3 != nullptr) ? lv_textarea_get_text(ui_TextArea3) : "";
  if (!hasUsableWifiSelection()) return;
  setKeyboardVisible(false);
  if (networkStartScreenProvisioning(selectedSsid, pw) && ui_Label56) {
    lv_label_set_text(ui_Label56, "连接中");
  }
}
static void onDisconnectClick(lv_event_t*) { networkCancelScreenProvisioning(); }

/* SquareLine exported "取消" as a label instead of a button.  Put an
 * invisible, fingertip-sized hit target over it. */
static void addNetworkTapTarget(lv_obj_t* parent, lv_coord_t x, lv_coord_t y,
                                lv_coord_t width, lv_event_cb_t callback) {
  if (parent == nullptr) return;
  lv_obj_t* target = lv_btn_create(parent);
  // Keep the exported visual dimensions, but make every interactive area at
  // least 44px high so it remains usable on the small resistive touch panel.
  lv_obj_set_size(target, width, 44);
  lv_obj_set_x(target, x);
  lv_obj_set_y(target, y);
  lv_obj_set_align(target, LV_ALIGN_CENTER);
  lv_obj_clear_flag(target, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_style_bg_opa(target, LV_OPA_TRANSP, LV_PART_MAIN | LV_STATE_DEFAULT);
  lv_obj_set_style_border_width(target, 0, LV_PART_MAIN | LV_STATE_DEFAULT);
  lv_obj_set_style_bg_color(target, lv_color_hex(0x0A71D1), LV_PART_MAIN | LV_STATE_PRESSED);
  lv_obj_set_style_bg_opa(target, 38, LV_PART_MAIN | LV_STATE_PRESSED);
  lv_obj_add_event_cb(target, callback, LV_EVENT_CLICKED, nullptr);
}

/* 网络页状态轮询：每次进入只扫描一次，避免扫描结果反复重置用户的操作。 */
static void updateNetworkScreen() {
  if (lv_scr_act() != ui_Screen6) return;
  const NetworkProvisionState st = networkProvisionState();
  const bool connected = (st == NetworkProvisionState::Connected) || isNetworkConnected();
  if (connected) {
    networkPageMode = NetworkPageMode::Connected;
    setKeyboardVisible(false);
    if (ui_Roller1) lv_obj_add_flag(ui_Roller1, LV_OBJ_FLAG_HIDDEN);
    if (ui_Container2) lv_obj_add_flag(ui_Container2, LV_OBJ_FLAG_HIDDEN);
    if (ui_Container4) lv_obj_clear_flag(ui_Container4, LV_OBJ_FLAG_HIDDEN);
    if (ui_Label78) lv_label_set_text(ui_Label78, selectedSsid[0] ? selectedSsid : "已连接");
    return;
  }

  if (!wifiScanRequested && !networkScanInProgress() &&
      st != NetworkProvisionState::Connecting) {
    wifiScanRequested = true;
    networkScanStart();
  }
  if (wifiScanRequested && !networkScanInProgress() && !wifiListPopulated) {
    wifiListPopulated = true;
    populateWifiRoller();
  }
  if (networkPageMode == NetworkPageMode::WifiList) {
    showWifiList();
  } else if (networkPageMode == NetworkPageMode::Password &&
             st == NetworkProvisionState::TimedOut) {
    if (ui_Label56) lv_label_set_text(ui_Label56, "重试");
  }
}

/* ---- 任务/指令页：显示指挥平台下发的最新任务 ---- */
static void updateTaskLabel() {
  if (ui_GpsCoord4 == nullptr) return;
  setLabelTextIfChanged(ui_GpsCoord4, hasDispatchTask() ? latestDispatchTitle() : "目前暂无任务调度");
}

static void hookControls() {
  if (ui_Slider1) lv_obj_add_event_cb(ui_Slider1, onBrightnessSlider, LV_EVENT_VALUE_CHANGED, nullptr);
  if (ui_Switch1) lv_obj_add_event_cb(ui_Switch1, onHeadlampSwitch, LV_EVENT_VALUE_CHANGED, nullptr);
  if (ui_Switch2) lv_obj_add_event_cb(ui_Switch2, onAutoSwitch, LV_EVENT_VALUE_CHANGED, nullptr);
  if (ui_Roller1) {
    lv_obj_add_event_cb(ui_Roller1, onRollerChanged, LV_EVENT_VALUE_CHANGED, nullptr);
    lv_obj_add_event_cb(ui_Roller1, onRollerClicked, LV_EVENT_CLICKED, nullptr);
  }
  if (ui_TextArea3) {
    lv_obj_add_event_cb(ui_TextArea3, onPasswordFocused, LV_EVENT_CLICKED, nullptr);
    lv_obj_add_event_cb(ui_TextArea3, onPasswordFocused, LV_EVENT_FOCUSED, nullptr);
  }
  if (ui_Keyboard2) {
    lv_keyboard_set_textarea(ui_Keyboard2, ui_TextArea3);
    lv_obj_add_event_cb(ui_Keyboard2, onKeyboardDone, LV_EVENT_READY, nullptr);
    lv_obj_add_event_cb(ui_Keyboard2, onKeyboardDone, LV_EVENT_CANCEL, nullptr);
  }
  if (ui_Button2) lv_obj_add_event_cb(ui_Button2, onConnectClick, LV_EVENT_CLICKED, nullptr);
  if (ui_Button3) lv_obj_add_event_cb(ui_Button3, onDisconnectClick, LV_EVENT_CLICKED, nullptr);
  // "取消" is a label in the export; the two original action buttons are
  // only 38px high.  Overlay transparent, fingertip-sized tap targets.
  addNetworkTapTarget(ui_Container2, 99, -41, 70, onCancelClick);
  addNetworkTapTarget(ui_Container4, 99, -41, 70, onCancelClick);
  addNetworkTapTarget(ui_Container2, 86, 20, 73, onConnectClick);
  addNetworkTapTarget(ui_Container4, 86, 20, 73, onDisconnectClick);
}

void tft_display_init() {
  ledcAttach(kTftBl, 5000, 8); ledcWrite(kTftBl, 180);
  SPI.begin(kTftSck, -1, kTftMosi, kTftCs);
  // 12MHz halves map redraw time while keeping a reasonable margin for the
  // current Dupont-wire display connection.
  tft.init(240, 320); tft.setSPISpeed(12000000); tft.invertDisplay(false); tft.setRotation(1);
  touchSpi.begin(kTouchSck, kTouchMiso, kTouchMosi, kTouchCs); pinMode(kTouchCs, OUTPUT); digitalWrite(kTouchCs, HIGH);

  lv_init();
  drawBuffer = static_cast<lv_color_t*>(heap_caps_malloc(kScreenW * kDrawRows * sizeof(lv_color_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (drawBuffer == nullptr) drawBuffer = static_cast<lv_color_t*>(malloc(kScreenW * kDrawRows * sizeof(lv_color_t)));
  if (drawBuffer == nullptr) { Serial.println("LVGL draw buffer allocation failed."); return; }
  lv_disp_draw_buf_init(&displayBuffer, drawBuffer, nullptr, kScreenW * kDrawRows);

  static lv_disp_drv_t disp;
  lv_disp_drv_init(&disp); disp.hor_res = kScreenW; disp.ver_res = kScreenH; disp.flush_cb = flushDisplay; disp.draw_buf = &displayBuffer; lv_disp_drv_register(&disp);
  static lv_indev_drv_t input;
  lv_indev_drv_init(&input); input.type = LV_INDEV_TYPE_POINTER; input.read_cb = touchRead; lv_indev_drv_register(&input);

  ui_init();   // ← SquareLine 生成的界面
  patchSquareLineImages();  // 兼容本次导出的 LVGL 9 索引色图标
  online_map_init(ui_Screen7);
  // SquareLine currently exports Screen6 as its start screen.  Keep boot on
  // the helmet home page without modifying generated ui.c.
  lv_scr_load(ui_Screen1);
  hookNavigation();   // 重挂导航事件（重导会丢，必须重挂）
  hookControls();     // 重挂设置/网络页控制事件

  // 图表设为滚动模式 + 量程（km/h）
  if (ui_GPSChart != nullptr) {
    lv_chart_set_update_mode(ui_GPSChart, LV_CHART_UPDATE_MODE_SHIFT);
    lv_chart_set_range(ui_GPSChart, LV_CHART_AXIS_PRIMARY_Y, 0, 120);
  }
  ready = true;
}

void tft_display_update(const char* statusText) {
  if (!ready) return;
  if (statusText != nullptr && strncmp(currentStatus, statusText, sizeof(currentStatus)) != 0) {
    strncpy(currentStatus, statusText, sizeof(currentStatus)); currentStatus[sizeof(currentStatus) - 1] = '\0';
  }
  const bool sosActive = strcmp(currentStatus, "SOS!") == 0;
  handleSosScreen(sosActive);
  updateStatusLabel();
  updateNetLabels();
  updateTimeLabels();
  updateGpsLabels();
  updateGpsChart();
  online_map_update();
  updateNetworkScreen();
  updateTaskLabel();

  const unsigned long now = millis();
  static unsigned long lastLvMs = 0;
  if (now != lastLvMs) { lv_tick_inc(now - lastLvMs); lastLvMs = now; }
  lv_timer_handler();
}
