#include "navigation_target.h"
#include "ct511n.h"
#include <Arduino.h>
#include <Preferences.h>
#include <math.h>
#include <string.h>

namespace {
constexpr uint32_t kMagic = 0x4E415631;
constexpr double kPi = 3.14159265358979323846;
struct Target {
  uint32_t magic;
  uint64_t issuedAt;
  double latitude, longitude;
  char requestId[64], name[161];
  bool active;
};
Target current{};
bool confirmed = false;
bool storageReady = false;
Preferences preferences;
double transformLat(double x, double y) {
  double r = -100 + 2*x + 3*y + .2*y*y + .1*x*y + .2*sqrt(fabs(x));
  r += (20*sin(6*x*kPi)+20*sin(2*x*kPi))*2/3;
  r += (20*sin(y*kPi)+40*sin(y*kPi/3))*2/3;
  return r + (160*sin(y*kPi/12)+320*sin(y*kPi/30))*2/3;
}
double transformLon(double x, double y) {
  double r = 300 + x + 2*y + .1*x*x + .1*x*y + .1*sqrt(fabs(x));
  r += (20*sin(6*x*kPi)+20*sin(2*x*kPi))*2/3;
  r += (20*sin(x*kPi)+40*sin(x*kPi/3))*2/3;
  return r + (150*sin(x*kPi/12)+300*sin(x*kPi/30))*2/3;
}
void gcjToWgs(double lat, double lon, double* wlat, double* wlon) {
  *wlat = lat; *wlon = lon;
  if (lon < 72.004 || lon > 137.8347 || lat < .8293 || lat > 55.8271) return;
  // Iterative inverse matches the website coordinate boundary, not mixed coordinates.
  for (int i = 0; i < 5; ++i) {
    const double rad = *wlat*kPi/180;
    double magic = sin(rad); magic = 1-.00669342162296594323*magic*magic;
    const double root = sqrt(magic), a = 6378245;
    const double dlat = transformLat(*wlon-105,*wlat-35)*180/((a*(1-.00669342162296594323))/(magic*root)*kPi);
    const double dlon = transformLon(*wlon-105,*wlat-35)*180/(a/root*cos(rad)*kPi);
    *wlat -= *wlat+dlat-lat; *wlon -= *wlon+dlon-lon;
  }
}
}
void navigation_init() {
  storageReady = preferences.begin("rescue-nav", false);
  if (storageReady && preferences.getBytesLength("target") == sizeof(Target)) {
    Target saved{};
    preferences.getBytes("target", &saved, sizeof(saved));
    if (saved.magic == kMagic && saved.requestId[63] == '\0' && saved.name[160] == '\0') current = saved;
  }
  confirmed = false;  // Restarted targets cannot present directions until current backend request is reconciled.
}
const char* navigation_request_id() { return current.requestId; }
bool navigation_confirmed() { return confirmed; }
bool navigation_accept(JsonVariantConst request, const char** error) {
  *error = "invalid_navigation";
  const char* id = request["requestId"] | "";
  const char* command = request["command"] | "";
  const char* system = request["coordinateSystem"] | "";
  const char* name = request["name"] | "";
  const uint64_t issued = request["issuedAt"] | static_cast<uint64_t>(0);
  if (!storageReady) { *error = "navigation_storage_unavailable"; return false; }
  if (strlen(id) == 0 || strlen(id) >= sizeof(current.requestId) || issued == 0 || request["protocolVersion"].as<int>() != 1) return false;
  const bool cancel = strcmp(command, "NAV_CANCEL") == 0;
  if (!cancel && strcmp(command, "NAVIGATE") != 0) return false;
  if (strcmp(system, "GCJ-02") != 0) { *error = "unsupported_coordinate_system"; return false; }
  if (strcmp(id, current.requestId) == 0) {
    if (issued != current.issuedAt || cancel == current.active) { *error = "conflicting_navigation_retry"; return false; }
    confirmed = true; return true;  // Idempotent retry after reconnect; do not write flash again.
  }
  if (issued <= current.issuedAt) { *error = "stale_navigation"; return false; }
  if (!request["latitude"].is<double>() || !request["longitude"].is<double>()) return false;
  double lat = request["latitude"].as<double>(), lon = request["longitude"].as<double>();
  if (!isfinite(lat) || !isfinite(lon) || fabs(lat) > 90 || fabs(lon) > 180 || (lat == 0 && lon == 0) || (!cancel && name[0] == '\0')) return false;
  Target candidate{}; candidate.magic = kMagic; candidate.issuedAt = issued; candidate.active = !cancel;
  snprintf(candidate.requestId, sizeof(candidate.requestId), "%s", id);
  // Keep whole UTF-8 bytes when trimming a long location name.
  size_t length = strnlen(name, sizeof(candidate.name)-1);
  while (length && (static_cast<unsigned char>(name[length]) & 0xC0) == 0x80) --length;
  memcpy(candidate.name, name, length);
  gcjToWgs(lat, lon, &candidate.latitude, &candidate.longitude);
  if (preferences.putBytes("target", &candidate, sizeof(candidate)) != sizeof(candidate)) {
    *error = "navigation_save_failed"; return false;
  }
  current = candidate; confirmed = true; return true;
}
void navigation_summary(char* output, size_t capacity) {
  if (!current.active) { snprintf(output, capacity, "NAV: no destination"); return; }
  if (!confirmed) { snprintf(output, capacity, "%s | cached: wait online check", current.name); return; }
  float lat = 0, lon = 0;
  if (!ct511n_last_gps(&lat, &lon)) { snprintf(output, capacity, "%s | waiting for GNSS fix", current.name); return; }
  const double r = kPi/180, a = lat*r, b = current.latitude*r;
  const double dl = (current.longitude-lon)*r, da = b-a;
  const double hav = sin(da/2)*sin(da/2)+cos(a)*cos(b)*sin(dl/2)*sin(dl/2);
  const double distance = 6371000*2*atan2(sqrt(fmax(0,hav)),sqrt(fmax(0,1-hav)));
  const double bearing = fmod(atan2(sin(dl)*cos(b),cos(a)*sin(b)-sin(a)*cos(b)*cos(dl))/r+360,360);
  // Bearing is true-north target azimuth, not a turn instruction or safe walking route.
  snprintf(output, capacity, "%s | %.0fm | N %.0f deg | direct only", current.name, distance, bearing);
}
