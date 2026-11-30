// Ported from wakeword-demo/main/broadcast.c. The microphone reads go through
// micReadRawSamples() (mutex-serialized) and the speaker writes through
// speakerWriteRaw() so broadcast playback, voice TTS and cue tones never
// interleave on the shared MAX98357A stream.
#include "broadcast.h"

#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "audio_output.h"
#include "microphone.h"

#define BROADCAST_SAMPLE_RATE 16000
#define BROADCAST_LOOP_INTERVAL_MS 8000
// The recording uses the unclipped >>16 shift so MultiNet can decode the
// speech, but that keeps the level around 25% of full scale. Amplify on store
// so the outdoor broadcast is clearly audible; clipping is clamped.
#define BROADCAST_GAIN 3

static const char *TAG = "broadcast";
static int16_t *s_audio;
static size_t s_audio_bytes;
static TaskHandle_t s_task;
static volatile bool s_playing;

static void broadcast_task(void *argument) {
    (void)argument;
    while (s_playing) {
        size_t offset = 0;
        while (s_playing && offset < s_audio_bytes) {
            const size_t chunk = s_audio_bytes - offset > 1024 ? 1024 : s_audio_bytes - offset;
            speakerWriteRaw((const char *)s_audio + offset, chunk);
            offset += chunk;
        }
        // Wait out the loop interval so the broadcast is periodic, not a
        // continuous wall of sound.
        for (int step = 0; step < BROADCAST_LOOP_INTERVAL_MS / 50 && s_playing; ++step) {
            vTaskDelay(pdMS_TO_TICKS(50));
        }
    }
    // Mark the task as gone before deleting ourselves so broadcast_stop can
    // wait for a clean exit. Deleting this task from another task while it is
    // inside i2s_write would leak an I2S DMA buffer and jam the speaker.
    s_task = NULL;
    vTaskDelete(NULL);
}

bool broadcast_init(void) {
    s_audio = NULL;
    s_audio_bytes = 0;
    s_task = NULL;
    s_playing = false;
    return true;
}

bool broadcast_has_recording(void) {
    return s_audio != NULL && s_audio_bytes > 0;
}

bool broadcast_record(int seconds) {
    broadcast_stop();

    const size_t sample_count = (size_t)BROADCAST_SAMPLE_RATE * seconds;
    const size_t bytes = sample_count * sizeof(int16_t);
    int16_t *audio = (int16_t *)heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (audio == NULL) {
        ESP_LOGE(TAG, "No memory for a %u-byte broadcast.", (unsigned)bytes);
        return false;
    }

    ESP_LOGI(TAG, "Recording broadcast for %d seconds. Speak now.", seconds);
    int32_t raw[256];
    size_t captured = 0;
    while (captured < sample_count) {
        size_t bytes_read = 0;
        if (!micReadRawSamples(raw, 256, &bytes_read, 250) || bytes_read == 0) {
            heap_caps_free(audio);
            return false;
        }
        const size_t got = bytes_read / sizeof(int32_t);
        const size_t take = got < (sample_count - captured) ? got : (sample_count - captured);
        for (size_t index = 0; index < take; ++index) {
            // Same unclipped shift the offline detector uses.
            audio[captured + index] = (int16_t)(raw[index] >> 16);
        }
        captured += take;
    }

    for (size_t index = 0; index < captured; ++index) {
        int32_t sample = (int32_t)audio[index] * BROADCAST_GAIN;
        if (sample > 32767) sample = 32767;
        else if (sample < -32768) sample = -32768;
        audio[index] = (int16_t)sample;
    }

    if (s_audio != NULL) {
        heap_caps_free(s_audio);
    }
    s_audio = audio;
    s_audio_bytes = bytes;
    ESP_LOGI(TAG, "Broadcast recorded: %u samples, %u bytes (gain x%d).",
             (unsigned)captured, (unsigned)bytes, BROADCAST_GAIN);
    return true;
}

bool broadcast_start(void) {
    if (!broadcast_has_recording()) {
        ESP_LOGW(TAG, "No recorded broadcast to play.");
        return false;
    }
    broadcast_stop();
    s_playing = true;
    if (xTaskCreate(broadcast_task, "broadcast", 4096, NULL, 5, &s_task) != pdPASS) {
        s_playing = false;
        s_task = NULL;
        ESP_LOGE(TAG, "Could not create the broadcast task.");
        return false;
    }
    ESP_LOGI(TAG, "Broadcast looping every %d ms.", BROADCAST_LOOP_INTERVAL_MS);
    return true;
}

bool broadcast_stop(void) {
    s_playing = false;
    // Let the loop task finish its current write chunk and delete itself,
    // rather than vTaskDelete which can strand an I2S DMA buffer.
    while (s_task != NULL) {
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    return true;
}

bool broadcast_clear(void) {
    broadcast_stop();
    if (s_audio != NULL) {
        heap_caps_free(s_audio);
        s_audio = NULL;
        s_audio_bytes = 0;
    }
    ESP_LOGI(TAG, "Broadcast cleared.");
    return true;
}

bool broadcast_is_active(void) {
    return s_playing;
}
