#include "helmet_network.h"

#include <Arduino.h>
#include <Preferences.h>
#include <WebServer.h>
#include <WiFi.h>

#include "wifi_secrets.h"

namespace {
constexpr unsigned long kReconnectIntervalMs = 30000;
constexpr unsigned long kProvisionTimeoutMs = 15000;
constexpr char kPrefsNs[] = "helmet_wifi";
constexpr char kKeySsid[] = "ssid";
constexpr char kKeyPass[] = "pass";
constexpr char kSoftApSsid[] = "JuhangHelmet";
constexpr size_t kMaxScanResults = 8;

unsigned long lastConnectAttemptMs = 0;
unsigned long lastDiagnosticMs = 0;
unsigned long provisionStartedMs = 0;
bool wasConnected = false;
bool hasSavedConfig = false;
bool smartConfigActive = false;
bool scanActive = false;
bool softApActive = false;

Preferences prefs;
WebServer softApServer(80);
NetworkAccessPoint scanResults[kMaxScanResults]{};
size_t scanResultCount = 0;
NetworkProvisionState provisionState = NetworkProvisionState::Idle;
String pendingSsid;
String pendingPass;
String previousSsid;
String previousPass;

enum class ProvisionSource : uint8_t { None, Screen, SoftAp };
ProvisionSource provisionSource = ProvisionSource::None;

bool loadSavedWiFi(String& ssid, String& pass) {
  prefs.begin(kPrefsNs, true);
  ssid = prefs.getString(kKeySsid, "");
  pass = prefs.getString(kKeyPass, "");
  const bool ok = ssid.length() > 0;
  prefs.end();
  return ok;
}

void saveWiFi(const char* ssid, const char* pass) {
  prefs.begin(kPrefsNs, false);
  prefs.putString(kKeySsid, ssid);
  prefs.putString(kKeyPass, pass);
  prefs.end();
  Serial.printf("Wi-Fi config saved to NVS: \"%s\"\n", ssid);
}

void onWiFiEvent(WiFiEvent_t event, WiFiEventInfo_t info) {
  if (event == ARDUINO_EVENT_WIFI_STA_DISCONNECTED) {
    Serial.printf("Wi-Fi disconnect reason=%d.\n", info.wifi_sta_disconnected.reason);
  }
}

void beginConnection(const char* ssid, const char* pass) {
  lastConnectAttemptMs = millis();
  WiFi.begin(ssid, pass);
  Serial.printf("Wi-Fi connection attempt started: \"%s\".\n", ssid);
}

bool isAsciiSsid(const String& ssid) {
  if (ssid.length() == 0 || ssid.length() > 32) return false;
  for (size_t i = 0; i < ssid.length(); ++i) {
    const uint8_t value = static_cast<uint8_t>(ssid[i]);
    if (value < 0x20 || value >= 0x7f) return false;
  }
  return true;
}

void restorePreviousConnection() {
  pendingSsid = "";
  pendingPass = "";
  provisionSource = ProvisionSource::None;
  WiFi.disconnect();
  WiFi.mode(softApActive ? WIFI_AP_STA : WIFI_STA);
  if (previousSsid.length() > 0) {
    beginConnection(previousSsid.c_str(), previousPass.c_str());
  } else if (WIFI_SSID[0] != '\0') {
    beginConnection(WIFI_SSID, WIFI_PASSWORD);
  }
}

void finishProvisioningSuccess() {
  saveWiFi(pendingSsid.c_str(), pendingPass.c_str());
  hasSavedConfig = true;
  provisionState = NetworkProvisionState::Connected;
  Serial.printf("Wi-Fi provisioning verified: \"%s\".\n", pendingSsid.c_str());
  pendingSsid = "";
  pendingPass = "";
  provisionSource = ProvisionSource::None;
  if (softApActive) {
    softApServer.stop();
    WiFi.softAPdisconnect(true);
    softApActive = false;
    WiFi.mode(WIFI_STA);
  }
}

void updateProvisioningAttempt() {
  if (provisionState != NetworkProvisionState::Connecting) return;
  if (WiFi.status() == WL_CONNECTED) {
    finishProvisioningSuccess();
    return;
  }
  if (millis() - provisionStartedMs < kProvisionTimeoutMs) return;

  provisionState = NetworkProvisionState::TimedOut;
  Serial.println("Wi-Fi provisioning timed out; restoring previous credentials.");
  // Keep the phone-hosted page alive after an error so another password can
  // be entered. Screen provisioning returns directly to its previous network.
  if (provisionSource == ProvisionSource::SoftAp) {
    pendingSsid = "";
    pendingPass = "";
    provisionSource = ProvisionSource::None;
    WiFi.disconnect();
    WiFi.mode(WIFI_AP_STA);
  } else {
    restorePreviousConnection();
  }
}

void startSmartConfig() {
  if (smartConfigActive) return;
  smartConfigActive = true;
  WiFi.beginSmartConfig();
  Serial.println("SmartConfig provisioning started.");
}

void persistSmartConfigIfConnected() {
  if (!smartConfigActive || WiFi.status() != WL_CONNECTED || !WiFi.smartConfigDone()) return;
  const String ssid = WiFi.SSID();
  if (ssid.length() == 0) return;
  saveWiFi(ssid.c_str(), WiFi.psk().c_str());
  hasSavedConfig = true;
  smartConfigActive = false;
}

const char kConfigPage[] PROGMEM = R"rawliteral(
<!DOCTYPE html><html><head><meta charset="utf-8"><meta name="viewport" content="width=device-width"><title>炬航头盔配网</title></head>
<body style="font-family:sans-serif;background:#0a1e2d;color:#e8f0f7;display:flex;justify-content:center;padding-top:30px"><div style="background:#0c2435;padding:24px;border-radius:12px;width:300px;text-align:center"><h2 style="color:#54d8ff">炬航头盔配网</h2><p style="color:#9ab3c5">连接验证成功后才会保存新网络</p><form method="POST" action="/config"><input name="ssid" placeholder="WiFi 名称" style="width:100%;padding:10px;margin:8px 0;box-sizing:border-box"><input name="pass" type="password" placeholder="WiFi 密码" style="width:100%;padding:10px;margin:8px 0;box-sizing:border-box"><button style="width:100%;padding:10px;background:#38d4ff;border:0;border-radius:6px;margin-top:12px">验证并连接</button></form></div></body></html>
)rawliteral";

void beginSoftApProvisioning() {
  if (softApActive) return;
  softApActive = true;
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP(kSoftApSsid);
  Serial.printf("SoftAP provisioning: SSID=%s IP=%s (open).\n", kSoftApSsid, WiFi.softAPIP().toString().c_str());
  // WebServer::handleClient() in the installed ESP32 core is a polling state
  // machine.  Do not add a blocking wait here: touch input is serviced every
  // loop while the phone completes its captive-portal probes in the
  // background.
  softApServer.on("/", HTTP_GET, []() { softApServer.send(200, "text/html", kConfigPage); });
  softApServer.on("/config", HTTP_POST, []() {
    String ssid = softApServer.arg("ssid");
    String pass = softApServer.arg("pass");
    ssid.trim();
    if (ssid.length() == 0 || ssid.length() > 32 || pass.length() > 63) {
      softApServer.send(400, "text/plain", "WiFi 名称或密码长度不正确");
      return;
    }
    previousSsid = "";
    previousPass = "";
    loadSavedWiFi(previousSsid, previousPass);
    pendingSsid = ssid;
    pendingPass = pass;
    provisionSource = ProvisionSource::SoftAp;
    provisionState = NetworkProvisionState::Connecting;
    provisionStartedMs = millis();
    WiFi.begin(pendingSsid.c_str(), pendingPass.c_str());
    softApServer.send(200, "text/html", "<h2>正在验证网络，请等待约 15 秒。</h2><p>成功后热点会自动关闭；失败可返回重新填写。</p>");
  });
  softApServer.begin();
}

void updateSoftApServer() {
  if (softApActive) softApServer.handleClient();
}

void updateScan() {
  if (!scanActive) return;
  const int found = WiFi.scanComplete();
  if (found == WIFI_SCAN_RUNNING) return;
  scanActive = false;
  scanResultCount = 0;
  if (found < 0) {
    provisionState = NetworkProvisionState::Failed;
    return;
  }
  for (int i = 0; i < found && scanResultCount < kMaxScanResults; ++i) {
    const String ssid = WiFi.SSID(i);
    if (!isAsciiSsid(ssid)) continue;
    bool duplicate = false;
    for (size_t j = 0; j < scanResultCount; ++j) {
      if (ssid == scanResults[j].ssid) { duplicate = true; break; }
    }
    if (duplicate) continue;
    NetworkAccessPoint& ap = scanResults[scanResultCount++];
    ssid.toCharArray(ap.ssid, sizeof(ap.ssid));
    ap.rssi = static_cast<int8_t>(WiFi.RSSI(i));
    ap.open = WiFi.encryptionType(i) == WIFI_AUTH_OPEN;
  }
  for (size_t i = 0; i < scanResultCount; ++i) {
    for (size_t j = i + 1; j < scanResultCount; ++j) {
      if (scanResults[j].rssi > scanResults[i].rssi) {
        const NetworkAccessPoint temp = scanResults[i];
        scanResults[i] = scanResults[j];
        scanResults[j] = temp;
      }
    }
  }
  WiFi.scanDelete();
  provisionState = NetworkProvisionState::Idle;
}
}  // namespace

void initNetwork() {
  WiFi.mode(WIFI_STA);
  WiFi.persistent(false);
  WiFi.setAutoReconnect(true);
  WiFi.onEvent(onWiFiEvent);
  String ssid, pass;
  hasSavedConfig = loadSavedWiFi(ssid, pass);
  if (hasSavedConfig) beginConnection(ssid.c_str(), pass.c_str());
  else if (WIFI_SSID[0] != '\0') beginConnection(WIFI_SSID, WIFI_PASSWORD);
  else startSmartConfig();
}

void updateNetwork() {
  updateScan();
  updateSoftApServer();
  updateProvisioningAttempt();
  const bool connected = WiFi.status() == WL_CONNECTED;
  if (connected && !wasConnected) Serial.printf("{\"device_id\":\"helmet_01\",\"network\":\"connected\",\"ip\":\"%s\"}\n", WiFi.localIP().toString().c_str());
  if (!connected && wasConnected) Serial.println("Wi-Fi disconnected. Retrying in the background.");
  persistSmartConfigIfConnected();

  if (!connected && provisionState != NetworkProvisionState::Connecting && !softApActive) {
    if (!hasSavedConfig && WIFI_SSID[0] != '\0' && !smartConfigActive) startSmartConfig();
    const wl_status_t status = WiFi.status();
    if (millis() - lastDiagnosticMs >= kReconnectIntervalMs) {
      lastDiagnosticMs = millis();
      Serial.printf("Wi-Fi pending: status=%d.\n", static_cast<int>(status));
    }
    const bool canBegin = status == WL_NO_SSID_AVAIL || status == WL_CONNECT_FAILED || status == WL_DISCONNECTED;
    if (canBegin && millis() - lastConnectAttemptMs >= kReconnectIntervalMs) {
      if (hasSavedConfig) { String ssid, pass; loadSavedWiFi(ssid, pass); beginConnection(ssid.c_str(), pass.c_str()); }
      else if (WIFI_SSID[0] != '\0') beginConnection(WIFI_SSID, WIFI_PASSWORD);
    }
  }
  wasConnected = connected;
}

bool isNetworkConnected() { return WiFi.status() == WL_CONNECTED; }

void networkStartSmartConfig() {
  // Legacy serial recovery path: do not erase a working network before a new
  // one has been verified. The screen and phone paths use the same safeguard.
  WiFi.disconnect();
  WiFi.mode(WIFI_STA);
  startSmartConfig();
}

void networkStartSoftApProvisioning() { beginSoftApProvisioning(); }
bool networkSoftApProvisioningActive() { return softApActive; }

void networkScanStart() {
  if (provisionState == NetworkProvisionState::Connecting) return;
  // A queued reconnect/SmartConfig operation races asynchronous scans on the
  // ESP32 and often returns an empty list even in a room full of APs.  Pause
  // those background flows only while the user is explicitly scanning.
  if (smartConfigActive) {
    WiFi.stopSmartConfig();
    smartConfigActive = false;
  }
  WiFi.scanDelete();
  scanResultCount = 0;
  WiFi.mode(softApActive ? WIFI_AP_STA : WIFI_STA);
  const int request = WiFi.scanNetworks(true, true, false, 300, 0);
  Serial.printf("Wi-Fi scan request=%d (AP=%d, STA=%d).\n", request, softApActive ? 1 : 0, WiFi.status());
  scanActive = request == WIFI_SCAN_RUNNING;
  provisionState = scanActive ? NetworkProvisionState::Scanning : NetworkProvisionState::Failed;
}

bool networkScanInProgress() { return scanActive; }
size_t networkScanCount() { return scanResultCount; }
bool networkScanGet(size_t index, NetworkAccessPoint* out) {
  if (out == nullptr || index >= scanResultCount) return false;
  *out = scanResults[index];
  return true;
}

bool networkStartScreenProvisioning(const char* ssid, const char* password) {
  if (ssid == nullptr || password == nullptr) return false;
  const String ssidValue(ssid);
  const String passwordValue(password);
  if (!isAsciiSsid(ssidValue) || passwordValue.length() > 63) return false;
  previousSsid = "";
  previousPass = "";
  loadSavedWiFi(previousSsid, previousPass);
  pendingSsid = ssidValue;
  pendingPass = passwordValue;
  provisionSource = ProvisionSource::Screen;
  provisionState = NetworkProvisionState::Connecting;
  provisionStartedMs = millis();
  WiFi.disconnect();
  WiFi.mode(WIFI_STA);
  beginConnection(pendingSsid.c_str(), pendingPass.c_str());
  return true;
}

void networkCancelScreenProvisioning() {
  if (scanActive) { WiFi.scanDelete(); scanActive = false; }
  if (provisionSource == ProvisionSource::Screen && provisionState == NetworkProvisionState::Connecting) restorePreviousConnection();
  provisionState = NetworkProvisionState::Idle;
}

NetworkProvisionState networkProvisionState() { return provisionState; }
