// Ported from wakeword-demo/main/voice_turn.cpp. The ESP-IDF networking layer
// (Wi-Fi, esp_http_client, mbedtls, cJSON) is replaced by the main firmware's
// existing cloud_relay + helmet_network helpers; WAV playback reuses
// playWavFromHttpUrl(); capture reuses captureMicrophoneWavBase64().
#include "voice_turn.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <audio_output.h>
#include <cloud_relay.h>
#include <esp_log.h>
#include <helmet_network.h>
#include <microphone.h>
#include <edge_media.h>
#include <platform_http.h>

#define VOICE_SAMPLE_RATE 16000
#define VOICE_CAPTURE_MS 2500

static const char *TAG = "voice_turn";

static void play_tone(uint32_t frequency_hz, uint32_t duration_ms) {
    int16_t samples[128];
    const uint32_t sample_total = VOICE_SAMPLE_RATE * duration_ms / 1000;
    for (uint32_t offset = 0; offset < sample_total; offset += 128) {
        const size_t count = sample_total - offset > 128 ? 128 : sample_total - offset;
        for (size_t index = 0; index < count; ++index) {
            const float phase = 6.2831853f * frequency_hz * (offset + index) /
                                VOICE_SAMPLE_RATE;
            samples[index] = (int16_t)(sinf(phase) * 4200.0f);
        }
        if (!speakerWriteRaw(samples, count * sizeof(int16_t))) return;
    }
}

static void play_record_cue(void) {
    play_tone(1046, 85);
    vTaskDelay(pdMS_TO_TICKS(75));
    play_tone(1319, 110);
}

void play_wake_cue(void) {
    play_tone(1046, 80);
    vTaskDelay(pdMS_TO_TICKS(70));
    play_tone(1319, 115);
}

void play_headlamp_on_cue(void) {
    play_tone(880, 90);
}

void play_headlamp_off_cue(void) {
    play_tone(660, 90);
}

void play_pending_module_cue(void) {
    // Dull single tone: the intent is understood but its module is not wired yet.
    play_tone(330, 200);
}

void play_status_offline_cue(void) {
    // Two descending tones: device state is captured but could not be spoken.
    play_tone(660, 90);
    vTaskDelay(pdMS_TO_TICKS(70));
    play_tone(440, 120);
}

void play_cloud_failure_cue(void) {
    // Three low descending tones: the cloud link failed.
    play_tone(440, 90);
    vTaskDelay(pdMS_TO_TICKS(60));
    play_tone(330, 90);
    vTaskDelay(pdMS_TO_TICKS(60));
    play_tone(220, 150);
}

void play_broadcast_record_cue(void) {
    // Two quick tones: speak your broadcast message now.
    play_tone(1046, 85);
    vTaskDelay(pdMS_TO_TICKS(75));
    play_tone(1319, 110);
}

void play_broadcast_saved_cue(void) {
    // Two bright rising tones: the broadcast message was saved.
    play_tone(1319, 90);
    vTaskDelay(pdMS_TO_TICKS(70));
    play_tone(1568, 120);
}

void play_distress_alarm(void) {
    // Loud, urgent three-beat bursts repeated twice.
    for (int round = 0; round < 2; ++round) {
        play_tone(880, 120);
        vTaskDelay(pdMS_TO_TICKS(60));
        play_tone(880, 120);
        vTaskDelay(pdMS_TO_TICKS(60));
        play_tone(880, 200);
        vTaskDelay(pdMS_TO_TICKS(120));
    }
}

bool is_voice_network_ready(void) {
    // Wi-Fi ownership stays with the main firmware's network module.
    return isNetworkConnected();
}

namespace {
struct TurnPoll {
    offline_intent_t intent = OFFLINE_INTENT_NONE;
    uint32_t lastRead = 0;
    uint32_t lastProgress = 0;
    bool listen = true;
};
bool pollTurn(void* value) {
    auto& state = *static_cast<TurnPoll*>(value);
    if (!is_voice_network_ready()) return false;
    const uint32_t now = millis();
    if (now - state.lastProgress >= 6000) {
        state.lastProgress = now;
        Serial.println("[voice] waiting for cloud; wake again to cancel");
        if (state.listen) play_tone(660, 45);
    }
    if (!state.listen || now - state.lastRead < 10) return true;
    state.lastRead = now;
    int32_t raw[160];
    int16_t pcm[160];
    size_t bytes = 0;
    if (!micReadRawSamples(raw, 160, &bytes, 0) || !bytes) return true;
    const size_t samples = min<size_t>(bytes / sizeof(int32_t), 160);
    for (size_t i = 0; i < samples; ++i) pcm[i] = static_cast<int16_t>(raw[i] >> 16);
    state.intent = offline_commands_detect_raw(pcm, samples);
    return state.intent == OFFLINE_INTENT_NONE;
}
}

bool start_cloud_voice_turn(offline_intent_t *out_intent) {
    *out_intent = OFFLINE_INTENT_NONE;
    if (!is_voice_network_ready()) {
        ESP_LOGW(TAG, "Cloud question skipped: Wi-Fi is still connecting.");
        return false;
    }
    TurnPoll polling;
    polling.lastProgress = millis();
    auto budget = platformIoBudget(35000, 20000, pollTurn, &polling);
    ScopedEdgeMediaPause mediaPause;
    if (!mediaPause.acquired()) {
        Serial.println("[voice] audio bridge busy; turn aborted safely");
        return false;
    }

    ESP_LOGI(TAG, "Speak now. Recording for %d seconds.", VOICE_CAPTURE_MS / 1000);
    play_record_cue();

    // Feed the same audio to the local command recognizer (unclipped >>16) so a
    // fixed command like "打开警示灯" executes INSTANTLY, without waiting for the
    // cloud ASR round-trip that used to delay every online command. Only speech
    // that is not a fixed command goes to the relay for free-form Q&A.
    String response;
    int statusCode = -1;
    bool request_sent = false;
    {
    String audioBase64;
    offline_intent_t local_intent = OFFLINE_INTENT_NONE;
    if (!captureMicrophoneWavBase64WithIntent(audioBase64, VOICE_CAPTURE_MS,
                                              &local_intent)) {
        ESP_LOGE(TAG, "Voice capture failed.");
        return false;
    }
    if (local_intent != OFFLINE_INTENT_NONE) {
        *out_intent = local_intent;
        ESP_LOGI(TAG, "Fixed command recognized locally during recording: %s",
                 offline_commands_name(local_intent));
        return true;
    }

    ESP_LOGI(TAG, "Uploading voice to the local AI relay.");
    // A spoken turn has a strict latency budget. Do not upload the same audio
    // again after a transport failure: on a weak hotspot, retries can multiply
    // one timeout into a minute-long wait. The wearer can wake and retry.
    offline_commands_raw_begin();
    Serial.println("[voice] uploading; wake again or say a fixed command to cancel this wait");
    request_sent = postVoiceAudio(audioBase64, response, statusCode, &budget);
    }  // Destroy the ~100 KB recording String before the next TLS handshake.
    if (polling.intent != OFFLINE_INTENT_NONE) {
        *out_intent = polling.intent;
        Serial.println("[voice] cloud wait interrupted by wearer");
        return true;
    }
    const bool uploaded = request_sent && statusCode == 200;
    if (request_sent && !uploaded) {
        ESP_LOGW(TAG, "Voice relay answered http=%d; not retrying.", statusCode);
    }
    if (!uploaded) {
        ESP_LOGE(TAG, "Voice relay failed (http=%d).", statusCode);
        return false;
    }

    const String transcript = extractJsonString(response, "transcript");
    if (transcript.length()) {
        // Fixed commands are matched against the reliable cloud transcript and
        // executed locally; the cloud TTS audio is then discarded.
        const offline_intent_t intent =
            offline_commands_match_transcript(transcript.c_str());
        Serial.printf("[tx] match_intent=%s\n",
                      offline_commands_name(intent));
        if (intent != OFFLINE_INTENT_NONE) {
            *out_intent = intent;
            ESP_LOGI(TAG, "Transcript routed as offline command: %s",
                     offline_commands_name(intent));
            return true;
        }
    }

    const String audioUrl = extractJsonString(response, "url");
    if (!audioUrl.length()) {
        ESP_LOGE(TAG, "Cloud relay returned no TTS URL.");
        return false;
    }

    ESP_LOGI(TAG, "Playing cloud AI answer.");
    polling.listen = false;  // Do not recognize the assistant's own spoken answer.
    const bool played = playWavFromHttpUrl(audioUrl, &budget);
    if (!played) {
        ESP_LOGE(TAG, "Cloud TTS playback failed or exceeded turn deadline.");
        return false;
    }
    ESP_LOGI(TAG, "Cloud voice turn completed.");
    return true;
}

bool speak_text_via_cloud(const char *text) {
    if (!is_voice_network_ready()) {
        ESP_LOGW(TAG, "Status speech skipped: Wi-Fi is still connecting.");
        return false;
    }
    if (text == NULL || text[0] == '\0') {
        return false;
    }

    ScopedEdgeMediaPause mediaPause;
    if (!mediaPause.acquired()) return false;
    auto budget = platformIoBudget(12000, 8000);
    // Status sentences use a fixed Chinese vocabulary, so no JSON escaping.
    const String requestBody = String("{\"text\":\"") + text + "\"}";
    String response;
    int statusCode = -1;
    if (!postRelayJson("/api/tts", requestBody, response, statusCode, &budget)) {
        ESP_LOGE(TAG, "TTS relay transport failed.");
        return false;
    }
    if (statusCode != 200) {
        ESP_LOGE(TAG, "TTS relay failed: http=%d", statusCode);
        return false;
    }

    const String wavUrl = extractJsonString(response, "url");
    if (!wavUrl.length()) {
        ESP_LOGE(TAG, "TTS relay returned no audio URL.");
        return false;
    }

    if (!playWavFromHttpUrl(wavUrl, &budget)) {
        ESP_LOGE(TAG, "Status TTS playback failed.");
        return false;
    }
    return true;
}
