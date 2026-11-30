#include "online_map.h"

#include <HTTPClient.h>
#include <PNGdec.h>
#include <WiFi.h>
#include <esp_heap_caps.h>
#include <new>

#include "cloud_secrets.h"
#include "ct511n.h"
#include "helmet_network.h"
#include "platform_http.h"
#include "ui/ui.h"

namespace {
constexpr int kMapWidth = 312;
constexpr int kMapHeight = 178;
constexpr size_t kMaxMapPngBytes = 350 * 1024;
constexpr float kDefaultLongitude = 121.296731f;
constexpr float kDefaultLatitude = 30.185925f;
constexpr int kMinZoom = 13;
constexpr int kMaxZoom = 18;
constexpr int kDefaultZoom = 16;
constexpr int kDragThresholdPx = 18;
constexpr size_t kMaxTrackPoints = 80;
constexpr float kTrackMinDistanceMeters = 3.0f;
constexpr unsigned long kTrackSampleMs = 1000;

lv_obj_t* mapCanvas = nullptr;
lv_obj_t* mapViewport = nullptr;
lv_obj_t* mapStatus = nullptr;
lv_obj_t* mapZoomIn = nullptr;
lv_obj_t* mapZoomOut = nullptr;
lv_obj_t* mapLocate = nullptr;
lv_obj_t* mapOverlay = nullptr;
lv_obj_t* mapMarker = nullptr;
lv_obj_t* mapTrack = nullptr;
lv_obj_t* mapCoordinate = nullptr;
lv_color_t* mapPixels = nullptr;
lv_img_dsc_t mapImageDescriptor{};
uint8_t* downloadedPng = nullptr;
size_t downloadedPngSize = 0;
uint32_t downloadedRevision = 0;
SemaphoreHandle_t mapLock = nullptr;
TaskHandle_t downloadTaskHandle = nullptr;
bool requestedForThisOpen = false;
uint32_t mapRevision = 1;
uint32_t requestedRevision = 0;
float mapLongitude = kDefaultLongitude;
float mapLatitude = kDefaultLatitude;
int mapZoom = kDefaultZoom;
lv_point_t mapPressPoint{};
bool mapPressActive = false;
int16_t mapGestureOriginX = 0, mapGestureOriginY = 0;
uint32_t lastVisualPanMs = 0;
int16_t lastVisualPanX = 0, lastVisualPanY = 0;
char mapError[64] = "";
struct TrackPoint { float latitude; float longitude; };
TrackPoint trackPoints[kMaxTrackPoints]{};
lv_point_t trackPixels[kMaxTrackPoints]{};
size_t trackPointCount = 0;
uint32_t lastTrackSampleMs = 0;
float lastTrackLatitude = 0.0f;
float lastTrackLongitude = 0.0f;
bool haveLastTrackPoint = false;
// PNGdec contains about 45KB of working state.  A static PNG object therefore
// lives in scarce internal RAM even before the map is opened, which starves
// Wi-Fi and makes LVGL input unreliable.  Allocate it in PSRAM only while a
// downloaded map is being decoded, then release it immediately.
PNG* mapPng = nullptr;

struct MapRequest {
  float longitude;
  float latitude;
  int zoom;
  uint32_t revision;
};

int decodePngLine(PNGDRAW* draw) {
  if (mapPixels == nullptr || draw == nullptr || draw->y >= kMapHeight) return 0;
  uint16_t line[kMapWidth];
  if (mapPng == nullptr) return 0;
  mapPng->getLineAsRGB565(draw, line, PNG_RGB565_LITTLE_ENDIAN, 0xFFFFFFFF);
  const int copyWidth = draw->iWidth < kMapWidth ? draw->iWidth : kMapWidth;
  memcpy(mapPixels + draw->y * kMapWidth, line, copyWidth * sizeof(uint16_t));
  return 1;
}

void setMapStatus(const char* text, uint32_t color) {
  if (mapStatus == nullptr) return;
  static char lastText[80] = "";
  static uint32_t lastColor = 0;
  if (strcmp(lastText, text) != 0) {
    lv_label_set_text(mapStatus, text);
    strncpy(lastText, text, sizeof(lastText) - 1);
    lastText[sizeof(lastText) - 1] = '\0';
  }
  if (lastColor != color) {
    lv_obj_set_style_text_color(mapStatus, lv_color_hex(color), LV_PART_MAIN | LV_STATE_DEFAULT);
    lastColor = color;
  }
}

void setMapCoordinate(const char* text) {
  if (mapCoordinate == nullptr) return;
  static char lastText[64] = "";
  if (strcmp(lastText, text) == 0) return;
  lv_label_set_text(mapCoordinate, text);
  strncpy(lastText, text, sizeof(lastText) - 1);
  lastText[sizeof(lastText) - 1] = '\0';
}

bool projectMapPoint(float latitude, float longitude, lv_point_t* point) {
  if (point == nullptr) return false;
  constexpr float kDegreesToRadians = 0.01745329252f;
  const float cosineLatitude = max(0.10f, cosf(mapLatitude * kDegreesToRadians));
  const float metersPerPixel = 156543.03392f * cosineLatitude / (1 << mapZoom);
  const float dxMeters = (longitude - mapLongitude) * 111320.0f * cosineLatitude;
  const float dyMeters = (latitude - mapLatitude) * 110540.0f;
  point->x = static_cast<lv_coord_t>(156.0f + dxMeters / metersPerPixel);
  point->y = static_cast<lv_coord_t>(89.0f - dyMeters / metersPerPixel);
  return point->x >= -12 && point->x <= kMapWidth + 12 &&
         point->y >= -12 && point->y <= kMapHeight + 12;
}

void requestMapRefresh(const char* status);

void recordGpsTrack() {
  const uint32_t now = millis();
  if (now - lastTrackSampleMs < kTrackSampleMs) return;
  lastTrackSampleMs = now;
  float latitude = 0.0f, longitude = 0.0f;
  if (!ct511n_last_gps(&latitude, &longitude)) return;

  if (haveLastTrackPoint) {
    constexpr float kDegreesToRadians = 0.01745329252f;
    const float dlat = (latitude - lastTrackLatitude) * 111320.0f;
    const float dlon = (longitude - lastTrackLongitude) * 111320.0f *
                       cosf(latitude * kDegreesToRadians);
    const float distance = sqrtf(dlat * dlat + dlon * dlon);
    if (distance < kTrackMinDistanceMeters) return;
    // A sudden multi-kilometre jump is normally a new GPS fix, not a real
    // walking segment. Start a fresh visible trace instead of drawing a long
    // line across the map.
    if (distance > 5000.0f) trackPointCount = 0;
  }
  if (trackPointCount >= kMaxTrackPoints) {
    memmove(trackPoints, trackPoints + 1,
            (kMaxTrackPoints - 1) * sizeof(trackPoints[0]));
    trackPointCount = kMaxTrackPoints - 1;
  }
  trackPoints[trackPointCount++] = {latitude, longitude};
  lastTrackLatitude = latitude;
  lastTrackLongitude = longitude;
  haveLastTrackPoint = true;
}

void updateMapOverlays() {
  if (mapOverlay == nullptr || mapMarker == nullptr || mapTrack == nullptr) return;
  float latitude = 0.0f, longitude = 0.0f;
  const bool fixed = ct511n_last_gps(&latitude, &longitude);
  if (fixed) {
    lv_point_t markerPoint{};
    if (projectMapPoint(latitude, longitude, &markerPoint)) {
      lv_obj_clear_flag(mapMarker, LV_OBJ_FLAG_HIDDEN);
      lv_obj_set_pos(mapMarker, markerPoint.x - 7, markerPoint.y - 7);
    } else {
      lv_obj_add_flag(mapMarker, LV_OBJ_FLAG_HIDDEN);
    }
    char coordinate[56];
    snprintf(coordinate, sizeof(coordinate), "GPS %.5f, %.5f", longitude, latitude);
    setMapCoordinate(coordinate);
  } else {
    lv_obj_add_flag(mapMarker, LV_OBJ_FLAG_HIDDEN);
    setMapCoordinate("GPS 定位中…");
  }

  size_t visibleCount = 0;
  for (size_t i = 0; i < trackPointCount && visibleCount < kMaxTrackPoints; ++i) {
    if (projectMapPoint(trackPoints[i].latitude, trackPoints[i].longitude,
                        &trackPixels[visibleCount])) {
      ++visibleCount;
    }
  }
  if (visibleCount >= 2) {
    lv_line_set_points(mapTrack, trackPixels, static_cast<uint16_t>(visibleCount));
    lv_obj_clear_flag(mapTrack, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_obj_add_flag(mapTrack, LV_OBJ_FLAG_HIDDEN);
  }
}

void recenterMap() {
  float latitude = 0.0f, longitude = 0.0f;
  if (!ct511n_last_gps(&latitude, &longitude)) {
    setMapStatus("等待 GPS 定位", 0xC2413B);
    return;
  }
  mapLatitude = constrain(latitude, 18.0f, 54.0f);
  mapLongitude = constrain(longitude, 73.0f, 136.0f);
  if (mapCanvas != nullptr) lv_obj_set_pos(mapCanvas, 0, 0);
  lastVisualPanX = lastVisualPanY = 0;
  requestMapRefresh("正在定位当前位置…");
}

void onLocate(lv_event_t*) { recenterMap(); }

void mapDownloadTask(void* argument) {
  MapRequest request = *static_cast<MapRequest*>(argument);
  heap_caps_free(argument);
  const String url = String(CLOUD_RELAY_URL) + "/api/map?lon=" +
                     String(request.longitude, 6) + "&lat=" +
                     String(request.latitude, 6) + "&zoom=" + String(request.zoom);
  PlatformEndpoint endpoint;
  auto transport = parsePlatformEndpoint(url, endpoint)
                       ? makePlatformHttpClient(endpoint) : std::unique_ptr<WiFiClient>{};
  HTTPClient http;
  uint8_t* result = nullptr;
  size_t resultSize = 0;
  if (!transport || !http.begin(*transport, url)) {
    strncpy(mapError, "在线地图请求初始化失败", sizeof(mapError) - 1);
  } else {
    http.setTimeout(6500);
    http.addHeader("X-Device-Token", CLOUD_RELAY_TOKEN);
    const int code = http.GET();
    const int length = http.getSize();
    if (code != HTTP_CODE_OK) {
      snprintf(mapError, sizeof(mapError), "在线地图服务错误 %d", code);
    } else if (length <= 0 || length > static_cast<int>(kMaxMapPngBytes)) {
      strncpy(mapError, "地图图片尺寸异常", sizeof(mapError) - 1);
    } else {
      result = static_cast<uint8_t*>(heap_caps_malloc(length, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
      if (result == nullptr) {
        strncpy(mapError, "地图内存不足", sizeof(mapError) - 1);
      } else {
        WiFiClient* stream = http.getStreamPtr();
        size_t offset = 0;
        const uint32_t deadline = millis() + 8000;
        while (offset < static_cast<size_t>(length) && millis() < deadline) {
          const size_t available = stream->available();
          if (available == 0) { vTaskDelay(pdMS_TO_TICKS(5)); continue; }
          const size_t wanted = min(available, static_cast<size_t>(length) - offset);
          const size_t read = stream->readBytes(result + offset, wanted);
          if (read == 0) break;
          offset += read;
        }
        if (offset == static_cast<size_t>(length)) resultSize = offset;
        else { heap_caps_free(result); result = nullptr; strncpy(mapError, "地图下载超时", sizeof(mapError) - 1); }
      }
    }
    http.end();
  }
  xSemaphoreTake(mapLock, portMAX_DELAY);
  if (downloadedPng) heap_caps_free(downloadedPng);
  downloadedPng = result;
  downloadedPngSize = resultSize;
  downloadedRevision = request.revision;
  downloadTaskHandle = nullptr;
  xSemaphoreGive(mapLock);
  vTaskDelete(nullptr);
}

void queueMap() {
  if (downloadTaskHandle != nullptr || !isNetworkConnected()) return;
  auto* request = static_cast<MapRequest*>(heap_caps_malloc(sizeof(MapRequest), MALLOC_CAP_8BIT));
  if (request == nullptr) {
    strncpy(mapError, "地图请求内存不足", sizeof(mapError) - 1);
    return;
  }
  request->longitude = mapLongitude;
  request->latitude = mapLatitude;
  request->zoom = mapZoom;
  request->revision = mapRevision;
  mapError[0] = '\0';
  if (xTaskCreatePinnedToCore(mapDownloadTask, "online_map", 8192, request, 1,
                              &downloadTaskHandle, 0) != pdPASS) {
    heap_caps_free(request);
    downloadTaskHandle = nullptr;
    strncpy(mapError, "无法启动地图下载", sizeof(mapError) - 1);
    return;
  }
  requestedRevision = mapRevision;
  setMapStatus("正在加载在线地图…", 0x31566D);
}

void decodeLatestMap() {
  uint8_t* data = nullptr;
  size_t size = 0;
  uint32_t revision = 0;
  xSemaphoreTake(mapLock, portMAX_DELAY);
  if (downloadedPng != nullptr && downloadedPngSize > 0) {
    data = downloadedPng; size = downloadedPngSize;
    downloadedPng = nullptr; downloadedPngSize = 0;
    revision = downloadedRevision;
  }
  xSemaphoreGive(mapLock);
  if (data == nullptr) return;
  if (revision != mapRevision) {
    heap_caps_free(data);  // response belongs to an earlier pan/zoom action
    return;
  }
  void* decoderMemory = heap_caps_malloc(sizeof(PNG), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (decoderMemory == nullptr) {
    heap_caps_free(data);
    setMapStatus("地图解码内存不足", 0xC2413B);
    return;
  }
  mapPng = new (decoderMemory) PNG();
  const int opened = mapPng->openRAM(data, static_cast<int>(size), decodePngLine);
  const int decoded = opened == PNG_SUCCESS ? mapPng->decode(nullptr, 0) : opened;
  mapPng->close();
  mapPng->~PNG();
  mapPng = nullptr;
  heap_caps_free(decoderMemory);
  heap_caps_free(data);
  if (decoded == PNG_SUCCESS) {
    // The old image may have been left at the user's drag offset while the
    // replacement was downloading. Snap back only after the replacement is
    // ready, so a drag never visibly jumps back to the old center.
    lv_obj_set_pos(mapCanvas, 0, 0);
    lastVisualPanX = lastVisualPanY = 0;
    lv_obj_invalidate(mapCanvas);
    updateMapOverlays();
    setMapStatus("在线地图", 0x31566D);
  } else {
    setMapStatus("地图图片解析失败", 0xC2413B);
  }
}

void requestMapRefresh(const char* status) {
  ++mapRevision;
  requestedRevision = 0;
  mapError[0] = '\0';
  setMapStatus(status, 0x31566D);
}

void panMap(int16_t deltaX, int16_t deltaY) {
  if (abs(deltaX) + abs(deltaY) < kDragThresholdPx) return;
  constexpr float kDegreesToRadians = 0.01745329252f;
  const float cosineLatitude = max(0.10f, cosf(mapLatitude * kDegreesToRadians));
  const float metersPerPixel = 156543.03392f * cosineLatitude / (1 << mapZoom);
  // Move the image with the finger: a right swipe reveals land to the west,
  // and a downward swipe reveals land to the north.
  mapLongitude -= static_cast<float>(deltaX) * metersPerPixel / (111320.0f * cosineLatitude);
  mapLatitude += static_cast<float>(deltaY) * metersPerPixel / 110540.0f;
  mapLongitude = constrain(mapLongitude, 73.0f, 136.0f);
  mapLatitude = constrain(mapLatitude, 18.0f, 54.0f);
  requestMapRefresh("正在更新在线地图…");
}

void changeZoom(int delta) {
  const int updatedZoom = constrain(mapZoom + delta, kMinZoom, kMaxZoom);
  if (updatedZoom == mapZoom) return;
  mapZoom = updatedZoom;
  requestMapRefresh("正在更新在线地图…");
}

void onMapTouch(lv_event_t* event) {
  const lv_event_code_t code = lv_event_get_code(event);
  if (code == LV_EVENT_PRESSED) {
    lv_indev_t* input = lv_indev_get_act();
    if (input != nullptr) {
      lv_indev_get_point(input, &mapPressPoint);
      mapGestureOriginX = lv_obj_get_x(mapCanvas);
      mapGestureOriginY = lv_obj_get_y(mapCanvas);
      mapPressActive = true;
      lv_obj_set_style_img_opa(mapCanvas, LV_OPA_70, LV_PART_MAIN);
    }
  } else if (code == LV_EVENT_PRESSING) {
    lv_indev_t* input = lv_indev_get_act();
    if (mapPressActive && input != nullptr) {
      lv_point_t current{};
      lv_indev_get_point(input, &current);
      const int16_t deltaX = current.x - mapPressPoint.x;
      const int16_t deltaY = current.y - mapPressPoint.y;
      // Move the already-rendered image inside the clipped viewport so the
      // gesture feels immediate. Throttle invalidations so the 12 MHz display
      // bus is not asked to redraw on every noisy input sample.
      const uint32_t now = millis();
      if (now - lastVisualPanMs >= 60 &&
          (abs(deltaX - lastVisualPanX) >= 4 || abs(deltaY - lastVisualPanY) >= 4)) {
        lv_obj_set_pos(mapCanvas, mapGestureOriginX + deltaX, mapGestureOriginY + deltaY);
        lastVisualPanMs = now;
        lastVisualPanX = deltaX;
        lastVisualPanY = deltaY;
      }
    }
  } else if (code == LV_EVENT_RELEASED) {
    lv_obj_set_style_img_opa(mapCanvas, LV_OPA_COVER, LV_PART_MAIN);
    lv_indev_t* input = lv_indev_get_act();
    if (mapPressActive && input != nullptr) {
      lv_point_t released{};
      lv_indev_get_point(input, &released);
      const int16_t deltaX = released.x - mapPressPoint.x;
      const int16_t deltaY = released.y - mapPressPoint.y;
      if (abs(deltaX) + abs(deltaY) < kDragThresholdPx) {
        lv_obj_set_pos(mapCanvas, 0, 0);
        lastVisualPanX = lastVisualPanY = 0;
      } else {
        // Keep the visual offset until the newly centered image is ready.
        panMap(deltaX, deltaY);
      }
    }
    mapPressActive = false;
  } else if (code == LV_EVENT_PRESS_LOST) {
    mapPressActive = false;
    lv_obj_set_pos(mapCanvas, 0, 0);
    lastVisualPanX = lastVisualPanY = 0;
    lv_obj_set_style_img_opa(mapCanvas, LV_OPA_COVER, LV_PART_MAIN);
  }
}

void onZoomIn(lv_event_t*) { changeZoom(1); }
void onZoomOut(lv_event_t*) { changeZoom(-1); }

lv_obj_t* createZoomButton(lv_obj_t* parent, const char* symbol, lv_coord_t x,
                           lv_coord_t y, lv_event_cb_t callback) {
  lv_obj_t* button = lv_btn_create(parent);
  lv_obj_set_size(button, 38, 34);
  lv_obj_set_pos(button, x, y);
  lv_obj_set_style_radius(button, 6, LV_PART_MAIN);
  lv_obj_set_style_bg_color(button, lv_color_hex(0x102A43), LV_PART_MAIN);
  lv_obj_set_style_bg_opa(button, LV_OPA_80, LV_PART_MAIN);
  lv_obj_set_style_bg_color(button, lv_color_hex(0x0A71D1), LV_PART_MAIN | LV_STATE_PRESSED);
  lv_obj_set_style_border_color(button, lv_color_white(), LV_PART_MAIN);
  lv_obj_set_style_border_width(button, 1, LV_PART_MAIN);
  lv_obj_add_event_cb(button, callback, LV_EVENT_CLICKED, nullptr);
  lv_obj_t* label = lv_label_create(button);
  lv_label_set_text(label, symbol);
  lv_obj_set_style_text_color(label, lv_color_white(), LV_PART_MAIN);
  lv_obj_center(label);
  return button;
}

lv_obj_t* createLocateButton(lv_obj_t* parent, lv_coord_t x, lv_coord_t y) {
  lv_obj_t* button = lv_btn_create(parent);
  lv_obj_set_size(button, 42, 34);
  lv_obj_set_pos(button, x, y);
  lv_obj_set_style_radius(button, 6, LV_PART_MAIN);
  lv_obj_set_style_bg_color(button, lv_color_hex(0x102A43), LV_PART_MAIN);
  lv_obj_set_style_bg_opa(button, LV_OPA_80, LV_PART_MAIN);
  lv_obj_set_style_bg_color(button, lv_color_hex(0x0A71D1), LV_PART_MAIN | LV_STATE_PRESSED);
  lv_obj_set_style_border_color(button, lv_color_white(), LV_PART_MAIN);
  lv_obj_set_style_border_width(button, 1, LV_PART_MAIN);
  lv_obj_add_event_cb(button, onLocate, LV_EVENT_CLICKED, nullptr);
  lv_obj_t* label = lv_label_create(button);
  lv_label_set_text(label, "定位");
  lv_obj_set_style_text_color(label, lv_color_white(), LV_PART_MAIN);
  lv_obj_center(label);
  return button;
}
}  // namespace

void online_map_init(lv_obj_t* screen) {
  if (screen == nullptr || mapCanvas != nullptr) return;
  mapLock = xSemaphoreCreateMutex();
  mapPixels = static_cast<lv_color_t*>(heap_caps_malloc(kMapWidth * kMapHeight * sizeof(lv_color_t),
                                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (mapLock == nullptr || mapPixels == nullptr) return;
  memset(mapPixels, 0xFF, kMapWidth * kMapHeight * sizeof(lv_color_t));
  // LVGL's Canvas widget is disabled in this firmware to save code space.
  // A normal image object can display the same PSRAM RGB565 buffer directly.
  mapImageDescriptor.header.cf = LV_IMG_CF_TRUE_COLOR;
  mapImageDescriptor.header.w = kMapWidth;
  mapImageDescriptor.header.h = kMapHeight;
  mapImageDescriptor.data_size = kMapWidth * kMapHeight * sizeof(lv_color_t);
  mapImageDescriptor.data = reinterpret_cast<const uint8_t*>(mapPixels);
  mapViewport = lv_obj_create(screen);
  lv_obj_set_size(mapViewport, kMapWidth, kMapHeight);
  lv_obj_set_pos(mapViewport, 4, 56);
  lv_obj_clear_flag(mapViewport, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_style_radius(mapViewport, 0, LV_PART_MAIN);
  lv_obj_set_style_pad_all(mapViewport, 0, LV_PART_MAIN);
  lv_obj_set_style_border_width(mapViewport, 0, LV_PART_MAIN);
  lv_obj_set_style_bg_opa(mapViewport, LV_OPA_TRANSP, LV_PART_MAIN);
  // Keep the input target fixed while the image child moves.  Moving the
  // clickable image itself makes LVGL emit PRESS_LOST as soon as it leaves
  // the finger, which previously snapped every drag back to the center.
  lv_obj_add_flag(mapViewport, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(mapViewport, onMapTouch, LV_EVENT_ALL, nullptr);
  mapCanvas = lv_img_create(mapViewport);
  lv_img_set_src(mapCanvas, &mapImageDescriptor);
  lv_obj_set_pos(mapCanvas, 0, 0);
  lv_obj_clear_flag(mapCanvas, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
  mapOverlay = lv_obj_create(mapCanvas);
  lv_obj_set_size(mapOverlay, kMapWidth, kMapHeight);
  lv_obj_set_pos(mapOverlay, 0, 0);
  lv_obj_clear_flag(mapOverlay, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_style_pad_all(mapOverlay, 0, LV_PART_MAIN);
  lv_obj_set_style_bg_opa(mapOverlay, LV_OPA_TRANSP, LV_PART_MAIN);

  mapTrack = lv_line_create(mapOverlay);
  lv_obj_set_style_line_color(mapTrack, lv_color_hex(0xE91E63), LV_PART_MAIN | LV_STATE_DEFAULT);
  lv_obj_set_style_line_width(mapTrack, 3, LV_PART_MAIN | LV_STATE_DEFAULT);
  lv_obj_set_style_line_rounded(mapTrack, true, LV_PART_MAIN | LV_STATE_DEFAULT);
  lv_obj_add_flag(mapTrack, LV_OBJ_FLAG_HIDDEN);

  mapMarker = lv_obj_create(mapOverlay);
  lv_obj_set_size(mapMarker, 14, 14);
  lv_obj_clear_flag(mapMarker, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_style_radius(mapMarker, LV_RADIUS_CIRCLE, LV_PART_MAIN | LV_STATE_DEFAULT);
  lv_obj_set_style_border_width(mapMarker, 2, LV_PART_MAIN | LV_STATE_DEFAULT);
  lv_obj_set_style_border_color(mapMarker, lv_color_white(), LV_PART_MAIN | LV_STATE_DEFAULT);
  lv_obj_set_style_bg_color(mapMarker, lv_color_hex(0xE94560), LV_PART_MAIN | LV_STATE_DEFAULT);
  lv_obj_set_style_bg_opa(mapMarker, LV_OPA_COVER, LV_PART_MAIN | LV_STATE_DEFAULT);
  lv_obj_add_flag(mapMarker, LV_OBJ_FLAG_HIDDEN);

  // Keep controls in the blank top bar, outside the map image and its gesture
  // target.  The locate button recenters only when explicitly pressed.
  mapZoomIn = createZoomButton(screen, "+", 196, 5, onZoomIn);
  mapZoomOut = createZoomButton(screen, "-", 236, 5, onZoomOut);
  mapLocate = createLocateButton(screen, 276, 5);
  mapCoordinate = lv_label_create(mapViewport);
  lv_obj_set_pos(mapCoordinate, 6, 6);
  lv_obj_set_style_text_color(mapCoordinate, lv_color_white(), LV_PART_MAIN | LV_STATE_DEFAULT);
  lv_obj_set_style_text_font(mapCoordinate, &ui_font_time_xxx, LV_PART_MAIN | LV_STATE_DEFAULT);
  lv_obj_set_style_bg_color(mapCoordinate, lv_color_hex(0x102A43), LV_PART_MAIN | LV_STATE_DEFAULT);
  lv_obj_set_style_bg_opa(mapCoordinate, LV_OPA_80, LV_PART_MAIN | LV_STATE_DEFAULT);
  lv_obj_set_style_pad_left(mapCoordinate, 4, LV_PART_MAIN | LV_STATE_DEFAULT);
  lv_obj_set_style_pad_right(mapCoordinate, 4, LV_PART_MAIN | LV_STATE_DEFAULT);
  mapStatus = lv_label_create(screen);
  lv_obj_set_pos(mapStatus, 10, 213);
  lv_obj_set_style_text_font(mapStatus, &ui_font_time_xxx, LV_PART_MAIN | LV_STATE_DEFAULT);
  setMapStatus("在线地图 · 拖动查看，定位回到当前位置", 0x31566D);
  setMapCoordinate("GPS 定位中…");
}

void online_map_update() {
  recordGpsTrack();
  updateMapOverlays();
  if (mapCanvas == nullptr || lv_scr_act() != ui_Screen7) {
    requestedForThisOpen = false;
    return;
  }
  if (!isNetworkConnected()) {
    if (downloadTaskHandle == nullptr) setMapStatus("在线地图不可用：请先连接 WiFi", 0xC2413B);
    return;
  }
  if (!requestedForThisOpen) {
    requestedForThisOpen = true;
    requestedRevision = 0;
  }
  if (requestedRevision != mapRevision && downloadTaskHandle == nullptr) queueMap();
  decodeLatestMap();
  if (mapError[0] != '\0' && downloadTaskHandle == nullptr) setMapStatus(mapError, 0xC2413B);
}
