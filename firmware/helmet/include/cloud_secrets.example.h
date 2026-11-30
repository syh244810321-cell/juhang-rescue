#pragma once

// Copy this file to cloud_secrets.h. Keep the actual file private.
// The HTTPS client verifies include/platform_server_trust.h; update that public
// certificate when the teammate rotates the temporary self-signed certificate.
constexpr char CLOUD_RELAY_URL[] = "REPLACE_ME";
constexpr char CLOUD_RELAY_TOKEN[] = "REPLACE_ME";
