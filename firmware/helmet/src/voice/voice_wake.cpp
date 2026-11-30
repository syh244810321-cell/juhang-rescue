// Always-on wake word task, ported from wakeword-demo's wakeword_task. Runs at
// priority 5 (above the Arduino loop task) so wake detection is never starved
// by sensor polling; all microphone reads in this task go through the
// mutex-serialized micReadRawSamples().
#include "voice_wake.h"

#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_mn_models.h"
#include "esp_timer.h"
#include "model_path.h"

#include "microphone.h"
#include "fall_detector.h"

#include "broadcast.h"
#include "local_tts.h"
#include "offline_commands.h"
#include "voice_controller.h"
#include "voice_turn.h"

#define WAKE_DEBOUNCE_US 1800000  // 1.8 s: ignore re-triggers right after a wake
#define TASK_STACK 16384

static const char *TAG = "voice_wake";

static void voiceWakeTask(void *argument) {
    (void)argument;

    srmodel_list_t *models = esp_srmodel_init("model");
    Serial.printf("[diag] esp_srmodel_init -> %p\n", (void *)models);
    if (models == NULL) {
        Serial.println("[diag] models NULL; voice disabled.");
        ESP_LOGE(TAG, "Model partition load failed; voice disabled.");
        vTaskDelete(NULL);
        return;
    }
    Serial.printf("[diag] models num=%d\n", models->num);
    for (int i = 0; i < models->num; i++) {
        Serial.printf("[diag]   model[%d]=%s\n", i,
                      models->model_name[i] ? models->model_name[i] : "(null)");
    }
    char *diag_mn = esp_srmodel_filter(models, ESP_MN_PREFIX, ESP_MN_CHINESE);
    Serial.printf("[diag] filter(mn,cn) -> %s\n", diag_mn ? diag_mn : "(null)");

    if (!offline_commands_init(models)) {
        ESP_LOGE(TAG, "Offline commands init failed; voice disabled.");
        vTaskDelete(NULL);
        return;
    }
    voice_controller_init();
    broadcast_init();
    // Offline spoken feedback comes from pre-generated clips (voice_clips.cpp)
    // via speakLocal(); no TTS engine to initialize.

    const int frame = offline_commands_frame_size();
    int32_t *raw = (int32_t *)heap_caps_malloc((size_t)frame * sizeof(int32_t),
                                               MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    int16_t *pcm = (int16_t *)heap_caps_malloc((size_t)frame * sizeof(int16_t),
                                               MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (raw == NULL || pcm == NULL) {
        ESP_LOGE(TAG, "Wake buffers failed; voice disabled.");
        vTaskDelete(NULL);
        return;
    }

    offline_commands_raw_begin();
    int64_t next_detection_us = 0;

    for (;;) {
        size_t bytes_read = 0;
        if (!micReadRawSamples(raw, (size_t)frame, &bytes_read, 150) ||
            bytes_read != (size_t)frame * sizeof(int32_t)) {
            continue;
        }
        for (int i = 0; i < frame; ++i) {
            // Wake/command path uses >>16 (unclipped) so MultiNet still
            // recognizes loud speech instead of clipping it.
            pcm[i] = (int16_t)(raw[i] >> 16);
        }

        // A newly confirmed fall opens the confirmation window. Non-blocking:
        // the prompt is played by poll_fall_confirm on the next detection tick
        // and the wearer's answer is caught by the normal detection loop below.
        // Only consume the flag while idle so a busy cloud turn is not
        // interrupted and the pending fall is handled on the next loop.
        if (!voice_controller_fall_confirm_active() &&
            voice_controller_can_wake_listen() &&
            fall_detector_consume_pending()) {
            printf("[fall] pending; opening confirmation window\n");
            voice_controller_begin_fall_confirm();
            offline_commands_raw_begin();
        }

        // Feed MultiNet whenever we may listen. During the fall confirmation,
        // only after the prompt has finished (fall_confirm_armed): the prompt
        // itself says "安全"/"需要帮助", so feeding the mic while it plays lets
        // the helmet cancel/report its own prompt.
        if (voice_controller_fall_confirm_armed() ||
            (voice_controller_can_wake_listen() &&
             esp_timer_get_time() >= next_detection_us)) {
            const offline_intent_t intent =
                offline_commands_detect_raw(pcm, (size_t)frame);

            if (voice_controller_fall_confirm_armed()) {
                // Route every detection (and the timeout) through the confirm
                // state machine; it returns true once cancel/report happened.
                if (voice_controller_poll_fall_confirm(intent)) {
                    // Window finished; reset MultiNet for normal wake listening.
                    offline_commands_raw_begin();
                }
            } else if (intent == OFFLINE_INTENT_WAKE) {
                ESP_LOGW(TAG, "WAKE WORD DETECTED");
                if (broadcast_is_active()) {
                    ESP_LOGI(TAG, "Pausing broadcast for the voice session.");
                    broadcast_stop();
                }
                play_wake_cue();
                next_detection_us = esp_timer_get_time() + WAKE_DEBOUNCE_US;
                ESP_LOGI(TAG, "Wake cue played. Routing the voice session.");
                // Reset so the command window, and then the wake loop, each
                // start from a clean MultiNet state.
                offline_commands_raw_begin();
                voice_controller_handle_wake();
                offline_commands_raw_begin();
            } else if (intent != OFFLINE_INTENT_NONE) {
                // A false candidate (some other command phrase) fired while
                // wake-listening. Reset the detection window so a stale
                // candidate cannot eat the next "炬航助手".
                offline_commands_raw_begin();
            }
        }

        // Let the low-priority diagnostic telemetry task take a short I2S
        // sample when enabled. At 16 kHz this 1-tick yield is negligible for
        // MultiNet but prevents telemetry from being starved forever.
        vTaskDelay(pdMS_TO_TICKS(1));
    }
}

extern "C" void initVoiceSystem(void) {
    Serial.println("[voice] school-cloud-20261020-r3: bounded voice, independent telemetry, truthful self-check");
    if (xTaskCreate(voiceWakeTask, "wakeword", TASK_STACK, NULL, 5, NULL) != pdPASS) {
        ESP_LOGE(TAG, "Could not create the wake task.");
        return;
    }
    ESP_LOGI(TAG, "Voice system started.");
}
