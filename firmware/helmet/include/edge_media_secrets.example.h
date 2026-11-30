#pragma once

// Copy to edge_media_secrets.h. Devices can use an Internet-enabled 2.4 GHz
// phone hotspot; the command browser does not have to be on that same hotspot.
// This verifies the teammate certificate in platform_server_trust.h.
constexpr bool EDGE_MEDIA_ENABLED = true;
constexpr char EDGE_MEDIA_BASE_URL[] = "REPLACE_ME";
constexpr char EDGE_MEDIA_DEVICE_ID[] = "REPLACE_ME";
// Must match EDGE_MEDIA_DEVICE_TOKEN on the server; never use the web password.
constexpr char EDGE_MEDIA_DEVICE_TOKEN[] = "REPLACE_ME";
