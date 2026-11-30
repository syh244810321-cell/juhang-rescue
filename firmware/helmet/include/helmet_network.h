#pragma once

#include <stddef.h>
#include <stdint.h>

struct NetworkAccessPoint {
  char ssid[33];
  int8_t rssi;
  bool open;
};

enum class NetworkProvisionState : uint8_t {
  Idle,
  Scanning,
  Connecting,
  Connected,
  Failed,
  TimedOut,
};

// Starts asynchronous Wi-Fi connection. It never blocks helmet safety logic.
// Uses the NVS-persisted SmartConfig credentials when available, otherwise the
// compiled-in wifi_secrets.h hotspot, otherwise opens SmartConfig.
void initNetwork();

// Maintains connection and retries after a hotspot drops out. Also completes
// SmartConfig provisioning (persists the handed-over credentials) and falls
// back to SmartConfig when no provisioned network can be reached.
void updateNetwork();

bool isNetworkConnected();

// Starts legacy SmartConfig recovery without erasing the last working network.
void networkStartSmartConfig();

// Opens the helmet's own SoftAP hotspot
// ("JuhangHelmet", open) serving a provisioning page at 192.168.4.1 so the
// companion app (or any browser) can submit the target Wi-Fi. No EspTouch needed.
void networkStartSoftApProvisioning();

// True while the helmet-owned provisioning hotspot and its web page are active.
bool networkSoftApProvisioningActive();

// Screen provisioning uses the same NVS persistence as the phone web page,
// but never overwrites the last working network until the new one connects.
void networkScanStart();
bool networkScanInProgress();
size_t networkScanCount();
bool networkScanGet(size_t index, NetworkAccessPoint* out);
bool networkStartScreenProvisioning(const char* ssid, const char* password);
void networkCancelScreenProvisioning();
NetworkProvisionState networkProvisionState();
