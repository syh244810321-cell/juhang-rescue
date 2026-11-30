#include "tft_display.h"

#include <Adafruit_GFX.h>
#include <Adafruit_ST7789.h>
#include <SPI.h>

#include "ct511n.h"
#include "hanzi_bitmaps.h"
#include "headlamp.h"
#include "helmet_network.h"
#include "mqtt_client.h"

namespace {
// This renderer intentionally uses direct GFX drawing only.  LVGL's flush
// path corrupted pixels on the current ST7789 + Dupont-wire assembly; direct
// primitives at 4 MHz are stable and keep the rest of the helmet unchanged.
constexpr int kTftSck = 38, kTftMosi = 39, kTftCs = 47, kTftDc = 5, kTftReset = 14, kTftBacklight = 18;
constexpr int kTouchSck = 8, kTouchMosi = 9, kTouchMiso = 10, kTouchCs = 21;
// ST7789 uses RGB565, not the 24-bit #RRGGBB values used in the web design.
constexpr uint16_t kWhite = ST77XX_WHITE, kNavy = 0x1148, kBlue = 0x13BF;
constexpr uint16_t kBluePale = 0xE71F, kText = 0x2230, kMuted = 0x7BEF;
constexpr uint16_t kLine = 0xD69A, kGreen = 0x1CA5, kAmber = 0xD2C0, kRed = 0xD8A6;
constexpr uint8_t kTouchCmdX = 0xD0, kTouchCmdY = 0x90, kTouchCmdZ1 = 0xB0, kTouchCmdZ2 = 0xC0;

Adafruit_ST7789 tft(kTftCs, kTftDc, kTftReset);
SPIClass touchSpi(HSPI);

enum class Page : uint8_t { Status, Location, Settings, NetworkList, Password, Result, Phone };
enum class KeyMode : uint8_t { Lower, Upper, Symbols };
Page page = Page::Status;
KeyMode keyMode = KeyMode::Lower;
char selectedSsid[33] = "";
char password[64] = "";
uint8_t brightnessPct = 70;
bool touchDown = false;
unsigned long lastTouchActiveMs = 0;
unsigned long touchIgnoreUntilMs = 0;
bool touchCandidate = false;
int16_t candidateX = 0, candidateY = 0;
unsigned long candidateSinceMs = 0;
bool primaryChromeValid = false;
// SOS is a safety state, not another navigation page.  It temporarily covers
// whichever page the wearer was using, then that page is restored on cancel.
bool sosAlertVisible = false;
unsigned long lastPageDraw = 0;
int lastScanDrawCount = -1;
bool lastScanDrawActive = false;
NetworkProvisionState lastResultDrawState = NetworkProvisionState::Idle;

uint16_t touchChannel(uint8_t command) {
  // The XPT2046 is on long Dupont leads.  1 MHz is deliberately conservative:
  // it costs only a few dozen microseconds per tap but is much less sensitive
  // to the ringing that otherwise makes pressure reads intermittent.
  touchSpi.beginTransaction(SPISettings(1000000, MSBFIRST, SPI_MODE0));
  digitalWrite(kTouchCs, LOW);
  touchSpi.transfer(command);
  const uint16_t value = touchSpi.transfer16(0) >> 3;
  digitalWrite(kTouchCs, HIGH);
  touchSpi.endTransaction();
  return value;
}

bool readTouch(int16_t& x, int16_t& y) {
  const uint16_t z1 = touchChannel(kTouchCmdZ1), z2 = touchChannel(kTouchCmdZ2);
  // Measured on this exact panel:
  //   released: Z1=0,    Z2=4095
  //   pressed:  Z1=206..2399, Z2=2062..2170
  // The previous permissive Z1>=8 rule let electrical noise impersonate a
  // stable finger and repeatedly redraw the page.  Require the measured
  // pressure envelope instead.
  const int pressure = static_cast<int>(z1) + 4095 - static_cast<int>(z2);
  const int gap = abs(static_cast<int>(z2) - static_cast<int>(z1));
  if (z1 < 100 || z1 >= 4090 || z2 > 4000 || (gap < 100 && pressure < 300)) return false;
  const uint16_t rawX = touchChannel(kTouchCmdX), rawY = touchChannel(kTouchCmdY);
  x = constrain(map(rawY, 250, 3850, 319, 0), 0, 319);
  // Bench data: a real bottom-bar press yielded raw X≈609.  The old mapping
  // turned it into y≈24 (the top bar), so no navigation button could fire.
  y = constrain(map(rawX, 250, 3850, 239, 0), 0, 239);
  return true;
}

void chinese(int16_t x, int16_t y, const char* text, uint16_t color) {
  while (text != nullptr && *text) {
    if ((static_cast<uint8_t>(*text) & 0x80) == 0) {
      tft.setTextColor(color); tft.setTextSize(1); tft.setCursor(x, y + 5); tft.write(*text++); x += 6; continue;
    }
    bool found = false;
    for (int i = 0; i < kHanziCount; ++i) {
      if (memcmp(text, kHanzi[i].utf8, 3) == 0) {
        tft.drawXBitmap(x, y, kHanzi[i].data, kHanzi[i].width, kHanzi[i].height, color);
        x += kHanzi[i].width; found = true; break;
      }
    }
    if (!found) x += 18;
    text += 3;
  }
}

void ascii(int16_t x, int16_t y, const char* value, uint16_t color, uint8_t size = 1) {
  tft.setTextColor(color); tft.setTextSize(size); tft.setCursor(x, y); tft.print(value);
}

void rounded(int x, int y, int w, int h, uint16_t fill, uint16_t border = kLine) {
  tft.fillRoundRect(x, y, w, h, 10, fill);
  if (border != fill) tft.drawRoundRect(x, y, w, h, 10, border);
}

void topBar(const char* title) {
  tft.fillRect(0, 0, 320, 31, kWhite);
  chinese(12, 6, "炬航救援", kNavy);
  chinese(113, 6, title, kMuted);
  ascii(250, 11, "TEAM 01", kBlue, 1);
  tft.drawFastHLine(10, 30, 300, kBlue);
}

void navItem(int x, const char* label, bool selected) {
  if (selected) tft.fillRoundRect(x + 19, 205, 68, 3, 2, kBlue);
  chinese(x + 34, 214, label, selected ? kBlue : kMuted);
}

void navigation() {
  tft.drawFastHLine(0, 201, 320, kLine);
  navItem(0, "状态", page == Page::Status);
  navItem(106, "定位", page == Page::Location);
  navItem(212, "设置", page == Page::Settings);
}

void drawPrimaryChrome() {
  tft.fillScreen(kWhite);
  chinese(12, 6, "炬航救援", kNavy);
  ascii(250, 11, "TEAM 01", kBlue, 1);
  tft.drawFastHLine(10, 30, 300, kBlue);
  // The bottom labels do not change between the three primary pages.  Keeping
  // them in the frame avoids sending thousands of unchanged pixels on every
  // tab switch while retaining large, predictable touch targets.
  tft.drawFastHLine(0, 201, 320, kLine);
  navItem(0, "状态", false);
  navItem(106, "定位", false);
  navItem(212, "设置", false);
  primaryChromeValid = true;
}

void beginPrimaryPage(const char* title, Page activePage) {
  if (!primaryChromeValid) drawPrimaryChrome();
  // Preserve the brand header and the fixed navigation labels; only the
  // changing content canvas is cleared. This reduces both SPI traffic and
  // the visible white flash when moving between Status, Location and Settings.
  tft.fillRect(0, 31, 320, 170, kWhite);
  tft.fillRect(105, 0, 132, 29, kWhite);
  chinese(113, 6, title, kMuted);
  // Clear only the old active marker, not the labels below it.
  tft.fillRect(0, 203, 320, 7, kWhite);
  const int x = activePage == Page::Status ? 0 : activePage == Page::Location ? 106 : 212;
  tft.fillRoundRect(x + 19, 205, 68, 3, 2, kBlue);
}

const char* deviceState(const char* statusText) {
  if (statusText && strcmp(statusText, "SOS!") == 0) return "求救中";
  if (statusText && strcmp(statusText, "FALL/HEAD") == 0) return "跌倒预警";
  if (statusText && strcmp(statusText, "OBSTACLE") == 0) return "障碍预警";
  return "正常";
}

void drawStatus(const char* statusText) {
  beginPrimaryPage("状态", Page::Status);
  rounded(10, 41, 300, 53, kNavy, kNavy);
  tft.fillCircle(34, 67, 15, kGreen);
  tft.drawLine(26, 67, 32, 73, kWhite); tft.drawLine(32, 73, 43, 59, kWhite);
  chinese(62, 49, "设备状态", 0xBFD6);
  chinese(62, 70, deviceState(statusText), kWhite);
  ascii(236, 58, "01", kWhite, 2); ascii(225, 78, "RESCUE", 0xBFD6, 1);

  rounded(10, 105, 300, 38, kWhite);
  chinese(20, 115, "网络", kMuted);
  const bool wifi = isNetworkConnected(), mqtt = isMqttConnected();
  tft.fillCircle(94, 124, 4, wifi ? kGreen : kAmber); ascii(103, 119, "WiFi", kText, 1);
  chinese(133, 114, wifi ? "在线" : "离线", wifi ? kGreen : kAmber);
  tft.fillCircle(207, 124, 4, mqtt ? kGreen : kAmber); ascii(216, 119, "MQTT", kText, 1);
  chinese(254, 114, mqtt ? "在线" : "离线", mqtt ? kGreen : kAmber);

  rounded(10, 153, 300, 38, kBluePale, kBluePale);
  chinese(20, 163, "当前任务", kMuted);
  ascii(112, 166, hasDispatchTask() ? latestDispatchTitle() : "STANDBY", kNavy, 1);
}

void drawLocation() {
  beginPrimaryPage("定位", Page::Location);
  rounded(10, 41, 300, 49, kWhite);
  float lat = 0, lon = 0; const bool fixed = ct511n_last_gps(&lat, &lon);
  tft.fillCircle(34, 65, 14, fixed ? kGreen : kAmber);
  tft.drawCircle(34, 65, 7, kWhite); tft.fillCircle(34, 65, 2, kWhite);
  chinese(62, 49, "定位状态", kMuted);
  chinese(62, 70, fixed ? "已定位" : "定位中", fixed ? kGreen : kAmber);
  ascii(235, 58, "GPS", fixed ? kGreen : kAmber, 2);

  rounded(10, 102, 145, 55, kBluePale, kBluePale);
  chinese(20, 109, "经度", kMuted);
  char lonText[18]; snprintf(lonText, sizeof(lonText), fixed ? "%.5f" : "--.-----", lon);
  ascii(20, 133, lonText, fixed ? kNavy : kMuted, 1);
  rounded(165, 102, 145, 55, kBluePale, kBluePale);
  chinese(175, 109, "纬度", kMuted);
  char latText[18]; snprintf(latText, sizeof(latText), fixed ? "%.5f" : "--.-----", lat);
  ascii(175, 133, latText, fixed ? kNavy : kMuted, 1);

  rounded(10, 168, 300, 24, kWhite);
  chinese(31, 171, "轨迹在网站查看", kMuted);
  ascii(207, 175, "GPS / 15s", kBlue, 1);
}

const char* lampText() {
  switch (getHeadlampMode()) {
    case HeadlampMode::ForceOn: return "ON";
    case HeadlampMode::ForceOff: return "OFF";
    default: return "AUTO";
  }
}

void drawSettings() {
  beginPrimaryPage("设置", Page::Settings);
  rounded(10, 42, 300, 48, kWhite);
  chinese(20, 57, "头灯", kNavy); ascii(94, 60, lampText(), kBlue, 2);
  rounded(226, 51, 68, 30, kBluePale, kBlue); ascii(237, 61, "MODE", kBlue, 1);
  rounded(10, 101, 300, 48, kWhite);
  // The old \"屏\" bitmap was visibly malformed on this panel.  The label is
  // intentionally shorter and clearer; the whole bar below is tappable.
  chinese(20, 116, "亮度", kNavy); tft.drawRoundRect(140, 120, 120, 10, 5, kLine);
  const int fill = 2 + (116 * brightnessPct) / 100;
  tft.fillRoundRect(142, 122, fill, 6, 3, kBlue);
  char percent[6]; snprintf(percent, sizeof(percent), "%u%%", brightnessPct); ascii(268, 116, percent, kBlue, 1);
  rounded(10, 160, 300, 32, kBluePale, kBluePale);
  chinese(20, 167, "网络配置", kNavy); ascii(220, 171, "WiFi >", kBlue, 1);
}

void drawNetworkList() {
  primaryChromeValid = false;
  tft.fillScreen(kWhite); topBar("设置");
  chinese(12, 40, "网络配置", kNavy); ascii(229, 46, "SCAN", kBlue, 1);
  tft.drawFastHLine(12, 58, 296, kLine);
  if (networkScanInProgress()) {
    chinese(83, 92, "正在", kBlue); ascii(83, 116, "SCANNING WiFi...", kBlue, 1);
  } else if (networkScanCount() == 0) {
    chinese(74, 90, "暂无网络", kMuted); ascii(62, 116, "Tap SCAN or WEB SETUP", kMuted, 1);
  } else {
    for (size_t i = 0; i < networkScanCount() && i < 4; ++i) {
      NetworkAccessPoint ap{}; networkScanGet(i, &ap);
      const int y = 65 + static_cast<int>(i) * 29;
      rounded(12, y, 296, 24, kWhite);
      ascii(24, y + 8, ap.ssid, kText, 1);
      char rssi[18]; snprintf(rssi, sizeof(rssi), "%ddBm", ap.rssi); ascii(240, y + 8, rssi, kMuted, 1);
    }
  }
  rounded(12, 185, 142, 32, kBluePale, kBlue); ascii(31, 197, "WEB SETUP", kBlue, 1);
  rounded(166, 185, 142, 32, kWhite); chinese(211, 192, "设置", kMuted);
}

void drawPassword() {
  primaryChromeValid = false;
  tft.fillScreen(kWhite); topBar("设置");
  ascii(12, 40, "WiFi PASSWORD", kNavy, 1); ascii(245, 40, "< BACK", kBlue, 1);
  ascii(12, 57, selectedSsid, kBlue, 1);
  rounded(10, 67, 300, 28, kWhite, kBlue);
  // The helmet keyboard is deliberately simple.  Showing what was typed is
  // more useful here than masking it: the wearer can correct a bad key before
  // starting the connection attempt.  Keep the tail visible for long keys.
  char visible[52]{};
  const size_t passwordLength = strlen(password);
  constexpr size_t kMaxVisibleChars = sizeof(visible) - 1;
  if (passwordLength > kMaxVisibleChars) {
    strncpy(visible + 3, password + passwordLength - (kMaxVisibleChars - 3), kMaxVisibleChars - 3);
    visible[0] = visible[1] = visible[2] = '.';
  } else {
    strncpy(visible, password, sizeof(visible) - 1);
  }
  ascii(18, 77, visible[0] ? visible : "Tap keys to enter password", visible[0] ? kText : kMuted, 1);
  const char* keys = keyMode == KeyMode::Lower ? "qwertyuiopasdfghjklzxcvbnm" : keyMode == KeyMode::Upper ? "QWERTYUIOPASDFGHJKLZXCVBNM" : "1234567890!@#-_./";
  const int lens[] = {10, 9, keyMode == KeyMode::Symbols ? 8 : 7};
  int offset = 0;
  for (int row = 0; row < 3; ++row) {
    const int w = 28, start = (320 - lens[row] * w) / 2, y = 105 + row * 23;
    for (int col = 0; col < lens[row]; ++col) {
      rounded(start + col * w, y, w - 3, 20, kBluePale, kLine);
      char c[2] = {keys[offset++], '\0'}; ascii(start + col * w + 8, y + 6, c, kNavy, 1);
    }
  }
  rounded(4, 178, 42, 28, keyMode == KeyMode::Lower ? kBluePale : kWhite, kBlue); ascii(12, 188, "abc", kBlue, 1);
  rounded(50, 178, 42, 28, keyMode == KeyMode::Upper ? kBluePale : kWhite, kBlue); ascii(57, 188, "ABC", kBlue, 1);
  rounded(96, 178, 42, 28, keyMode == KeyMode::Symbols ? kBluePale : kWhite, kBlue); ascii(102, 188, "123", kBlue, 1);
  rounded(142, 178, 44, 28, kWhite, kLine); ascii(148, 188, "DEL", kMuted, 1);
  rounded(190, 178, 44, 28, kWhite, kLine); ascii(198, 188, "CLR", kMuted, 1);
  rounded(238, 178, 78, 28, kBlue, kBlue); ascii(254, 188, "JOIN", kWhite, 1);
  ascii(12, 218, "Visible while typing. Saved only after success.", kMuted, 1);
}

void drawResult() {
  primaryChromeValid = false;
  tft.fillScreen(kWhite); topBar("设置");
  const NetworkProvisionState state = networkProvisionState();
  const bool connecting = state == NetworkProvisionState::Connecting;
  const bool success = state == NetworkProvisionState::Connected;
  tft.fillCircle(160, 92, 32, connecting ? kBlue : success ? kGreen : kRed);
  ascii(132, 84, connecting ? "..." : success ? "OK" : "!", kWhite, 3);
  ascii(88, 143, connecting ? "CONNECTING" : success ? "CONNECTED" : "NOT CONNECTED", connecting ? kBlue : success ? kGreen : kRed, 2);
  ascii(62, 169, connecting ? "Checking network, up to 15 seconds" : success ? "Credentials saved to device" : "Previous WiFi remains available", kMuted, 1);
  rounded(104, 193, 112, 30, kBluePale, kBlue); ascii(140, 203, "BACK", kBlue, 1);
}

void drawPhone() {
  primaryChromeValid = false;
  tft.fillScreen(kWhite); topBar("设置");
  chinese(72, 58, "网络配置", kNavy);
  ascii(40, 91, "1. Connect JuhangHelmet", kText, 1);
  ascii(40, 114, "2. Open 192.168.4.1", kBlue, 1);
  ascii(40, 137, "3. Enter target WiFi + password", kMuted, 1);
  ascii(40, 160, "Helmet AP only; it is not Internet.", kMuted, 1);
  rounded(104, 193, 112, 30, kBluePale, kBlue); chinese(140, 199, "设置", kBlue);
}

void drawSosAlert() {
  primaryChromeValid = false;
  tft.fillScreen(ST77XX_RED);
  tft.fillRect(0, 0, 320, 34, kNavy);
  ascii(12, 12, "RESCUE HELMET", kWhite, 1);
  ascii(241, 12, "TEAM 01", kWhite, 1);

  // Four separated rows: warning icon, SOS title, state, then cancellation.
  // Keeping the icon above the title avoids the overlap visible on the 240 px
  // panel when the old 42 px circle extended into the large SOS glyphs.
  tft.drawCircle(160, 68, 21, kWhite);
  tft.drawFastVLine(160, 57, 12, kWhite);
  tft.fillCircle(160, 77, 2, kWhite);
  ascii(112, 104, "SOS", kWhite, 4);
  chinese(125, 145, "求救中", kWhite);
  ascii(68, 176, "EMERGENCY SIGNAL SENT", kWhite, 1);
  tft.fillRoundRect(18, 202, 284, 27, 8, kNavy);
  ascii(47, 211, "HOLD SOS BUTTON 2s TO CANCEL", kWhite, 1);
}

void drawPage(const char* statusText) {
  if (page == Page::Status) drawStatus(statusText);
  else if (page == Page::Location) drawLocation();
  else if (page == Page::Settings) drawSettings();
  else if (page == Page::NetworkList) drawNetworkList();
  else if (page == Page::Password) drawPassword();
  else if (page == Page::Result) drawResult();
  else drawPhone();
  lastPageDraw = millis();
  if (page == Page::NetworkList) {
    lastScanDrawCount = static_cast<int>(networkScanCount());
    lastScanDrawActive = networkScanInProgress();
  }
  if (page == Page::Result) lastResultDrawState = networkProvisionState();
}

void setPage(Page target, const char* statusText) {
  page = target;
  // The input release filter already requires 240 ms of stable release.  A
  // short 350 ms navigation lock still absorbs a re-assertion from long
  // Dupont leads, without imposing the previous, visibly sluggish 700 ms
  // pause before the next page can be selected.
  touchIgnoreUntilMs = millis() + 350;
  drawPage(statusText);
}

void appendKey(char value) {
  const size_t length = strlen(password);
  if (length < sizeof(password) - 1) { password[length] = value; password[length + 1] = '\0'; }
}

void handlePasswordTap(int x, int y, const char* statusText) {
  if (y >= 178 && y < 208) {
    if (x < 48) keyMode = KeyMode::Lower;
    else if (x < 94) keyMode = KeyMode::Upper;
    else if (x < 140) keyMode = KeyMode::Symbols;
    else if (x < 188) { const size_t n = strlen(password); if (n) password[n - 1] = '\0'; }
    else if (x < 236) password[0] = '\0';
    else if (networkStartScreenProvisioning(selectedSsid, password)) setPage(Page::Result, statusText);
    drawPage(statusText); return;
  }
  if (y < 105 || y >= 174) return;
  const int row = (y - 105) / 23;
  const char* keys = keyMode == KeyMode::Lower ? "qwertyuiopasdfghjklzxcvbnm" : keyMode == KeyMode::Upper ? "QWERTYUIOPASDFGHJKLZXCVBNM" : "1234567890!@#-_./";
  const int lens[] = {10, 9, keyMode == KeyMode::Symbols ? 8 : 7};
  if (row < 0 || row > 2) return;
  const int start = (320 - lens[row] * 28) / 2, col = (x - start) / 28;
  if (col < 0 || col >= lens[row] || x < start + col * 28 || x > start + col * 28 + 25) return;
  int offset = 0; for (int i = 0; i < row; ++i) offset += lens[i]; appendKey(keys[offset + col]); drawPage(statusText);
}

void handleTap(int x, int y, const char* statusText) {
  if ((page == Page::Status || page == Page::Location || page == Page::Settings) && y >= 195) {
    setPage(x < 106 ? Page::Status : x < 212 ? Page::Location : Page::Settings, statusText); return;
  }
  if (page == Page::Settings) {
    if (y >= 42 && y < 92) {
      const HeadlampMode mode = getHeadlampMode();
      setHeadlampMode(mode == HeadlampMode::Auto ? HeadlampMode::ForceOn : mode == HeadlampMode::ForceOn ? HeadlampMode::ForceOff : HeadlampMode::Auto);
      drawPage(statusText);
    } else if (y >= 101 && y < 150) {
      // Full-width hit area: users can tap anywhere along the visible bar.
      brightnessPct = static_cast<uint8_t>(constrain(map(x, 140, 260, 20, 100), 20, 100));
      const uint8_t duty = static_cast<uint8_t>(32 + (223UL * brightnessPct) / 100UL);
      ledcWrite(kTftBacklight, duty);
      drawPage(statusText);
    } else if (y >= 153) { networkScanStart(); setPage(Page::NetworkList, statusText); }
    return;
  }
  if (page == Page::NetworkList) {
    if (y < 58 && x > 210) { networkScanStart(); drawPage(statusText); return; }
    if (y >= 65 && y < 181) {
      const size_t index = static_cast<size_t>((y - 65) / 29); NetworkAccessPoint ap{};
      if (networkScanGet(index, &ap)) { strncpy(selectedSsid, ap.ssid, sizeof(selectedSsid)); selectedSsid[sizeof(selectedSsid) - 1] = '\0'; password[0] = '\0'; setPage(Page::Password, statusText); }
    } else if (y >= 183 && x < 160) { networkStartSoftApProvisioning(); setPage(Page::Phone, statusText); }
    else if (y >= 183) setPage(Page::Settings, statusText);
    return;
  }
  if (page == Page::Password) { if (y < 62 && x > 220) setPage(Page::NetworkList, statusText); else handlePasswordTap(x, y, statusText); return; }
  if (page == Page::Result) { if (y >= 185) { networkCancelScreenProvisioning(); setPage(Page::NetworkList, statusText); } return; }
  if (page == Page::Phone && y >= 185) { setPage(Page::NetworkList, statusText); }
}
}  // namespace

void tft_display_init() {
  ledcAttach(kTftBacklight, 5000, 8); ledcWrite(kTftBacklight, 180);
  SPI.begin(kTftSck, -1, kTftMosi, kTftCs);
  // 12 MHz keeps a useful signal-integrity margin for the Dupont-wire setup
  // while reducing the visible full-page redraw latency by another third over
  // the previously verified 8 MHz setting.  Do not raise it further until it
  // has passed an on-device stability check.
  tft.init(240, 320); tft.setSPISpeed(12000000); tft.invertDisplay(false); tft.setRotation(1);
  touchSpi.begin(kTouchSck, kTouchMiso, kTouchMosi, kTouchCs); pinMode(kTouchCs, OUTPUT); digitalWrite(kTouchCs, HIGH);
  drawPage("NORMAL");
}

void tft_display_update(const char* statusText) {
  const bool sosActive = statusText != nullptr && strcmp(statusText, "SOS!") == 0;
  if (sosActive) {
    if (!sosAlertVisible) {
      sosAlertVisible = true;
      drawSosAlert();
    }
    // A physical hold is the only cancellation path.  Ignore touch while SOS
    // is active so a stray touch cannot hide a real emergency state.
    return;
  }
  if (sosAlertVisible) {
    sosAlertVisible = false;
    primaryChromeValid = false;
    // The long-press cancellation changed the event to normal. Restore the
    // page that was visible before the full-screen safety overlay appeared.
    drawPage(statusText);
  }

  int16_t x = 0, y = 0;
  if (readTouch(x, y)) {
    lastTouchActiveMs = millis();
    if (!touchDown && millis() >= touchIgnoreUntilMs) {
      // A real finger produces several consecutive coordinates in the same
      // small area.  Floating/noisy XPT2046 lines produce isolated jumps;
      // require a stable 40 ms contact before it is allowed to redraw a page.
      if (!touchCandidate || abs(x - candidateX) > 18 || abs(y - candidateY) > 18) {
        touchCandidate = true;
        candidateX = x;
        candidateY = y;
        candidateSinceMs = millis();
      } else if (millis() - candidateSinceMs >= 40) {
        touchCandidate = false;
        touchDown = true;
        handleTap(x, y, statusText);
      }
    }
  } else if (touchDown && millis() - lastTouchActiveMs >= 240) {
    // The XPT2046 can briefly report "not pressed" over long Dupont leads
    // while a finger is still on the panel.  Do not turn one press into two
    // page taps unless it has been released stably for 240 ms.
    touchDown = false;
  } else if (touchCandidate && millis() - lastTouchActiveMs >= 100) {
    touchCandidate = false;
  }
  // Direct GFX has no retained scene graph.  A periodic full redraw therefore
  // looks like visible flicker and can steal the user's tap.  Refresh only the
  // two provisioning views when their actual network state changes.
  if (page == Page::NetworkList) {
    const int count = static_cast<int>(networkScanCount());
    const bool active = networkScanInProgress();
    if (count != lastScanDrawCount || active != lastScanDrawActive) drawPage(statusText);
  } else if (page == Page::Result && networkProvisionState() != lastResultDrawState) {
    drawPage(statusText);
  }
}
