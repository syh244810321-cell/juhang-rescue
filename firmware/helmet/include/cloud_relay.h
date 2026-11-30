#pragma once

#include <Arduino.h>
#include "bounded_http_io.h"

// Extracts the value of a string JSON field, e.g. extractJsonString(json, "url").
// Used by the ported voice module for /api/tts and /api/voice-turn responses.
String extractJsonString(const String& json, const String& key);

// POSTs a Base64 WAV payload to /api/voice-turn (ASR + Qwen + TTS on the relay).
bool postVoiceAudio(const String& audioBase64, String& responseBody,
                    int& statusCode, bounded_http::Budget* budget = nullptr);

// POSTs an arbitrary JSON body to a relay path, e.g. "/api/tts" or "/api/events".
// Returns false on socket/transport failure; HTTP non-200 is reported in
// statusCode with the body in responseBody.
bool postRelayJson(const char* path, const String& jsonBody,
                   String& responseBody, int& statusCode, bounded_http::Budget* budget = nullptr);

// Sends a non-billable health request to the laptop relay for hotspot checks.
void checkCloudRelayHealth();

// Sends one short rescue-context question through the local relay to Qwen.
// Trigger it manually with serial command 'q'.
void requestCloudTextTurn();

// Requests a concise Qwen reply, then downloads and plays its cloud TTS WAV.
// Trigger it manually with serial command 'v'.
void requestCloudVoiceTurn();

// Records a spoken question, sends it through ASR + Qwen + TTS, then plays
// the returned safety reply. Trigger manually with serial 't'.
void requestCloudMicrophoneTurn();
