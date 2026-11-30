#pragma once
#include <Arduino.h>

// Authenticated, certificate-verified cloud API transport. No browser login or
// microphone permission is involved in JPEG uploads.
bool cameraCloudRequest(const char* method, const String& path,
                        const String& contentType, const String& prefix,
                        const uint8_t* bytes, size_t count, const String& suffix,
                        int& status, String& response, uint32_t timeoutMs = 15000);
