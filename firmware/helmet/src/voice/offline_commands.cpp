// Ported from wakeword-demo/main/offline_commands.c. The only functional
// change: the standalone listen window reads the shared microphone through
// micReadRawSamples() (mutex-serialized) instead of calling i2s_read directly,
// so it can never interleave with the always-on wake task's detection stream.
#include "offline_commands.h"

#include <stdlib.h>
#include <string.h>

#include "esp_log.h"
#include "esp_mn_models.h"
#include "esp_mn_speech_commands.h"
#include "esp_timer.h"

#include "microphone.h"

// Offline mode waits this long after the wake cue for a fixed command. This
// window only affects offline mode (online goes straight to the cloud), so it
// can be generous enough to cover reacting to the cue plus saying a command.
#define COMMAND_LISTEN_MS 3500
// MultiNet's internal detection window. It covers the whole cloud recording
// so an online user who says a fixed command anywhere in the recording is
// still caught; the offline mode ends its own window via COMMAND_LISTEN_MS.
#define MULTINET_LISTEN_MS 3000
// The wake phrase is kept at a higher bar so ambient noise does not wake the
// helmet constantly; action commands (which the user says deliberately right
// after a wake) use a lower bar so borderline detections still fire.
#define WAKE_CONFIDENCE 0.13f
#define COMMAND_CONFIDENCE 0.12f
// The distress confirm ("确认求援") and the fall-safe abort ("安全"/"取消")
// are only acted on inside their confirmation flows, so a borderline
// detection must still pass — missing a real confirm (or a real "安全" that
// would cancel a false fall report) is worse than a spurious one.
#define DISTRESS_CONFIRM_CONFIDENCE 0.10f

static const char *TAG = "offline_commands";
static esp_mn_iface_t *s_multinet;
static model_iface_data_t *s_model_data;
static int s_chunk_size;
static int16_t *s_raw_frame;
static size_t s_raw_frame_samples;
static bool s_ready;

typedef struct {
    offline_intent_t intent;
    const char *han;    // grapheme (phrase text, echoed back by MultiNet)
    const char *pinyin; // phonemes the mn6_cn model understands
} command_phrase_t;

static const command_phrase_t k_commands[] = {
    // The mn6_cn model tokenizes phonemes SentencePiece-style: every pinyin
    // syllable is prefixed with U+2581 ("▁", no spaces). The Arduino esp-sr
    // build routes esp_mn_commands_add() through the English flite_g2p (which
    // rejects Chinese), so registration uses esp_mn_commands_phoneme_add()
    // with the exact ▁-prefixed phoneme string. The wake phrase is a command
    // too, so MultiNet can be the always-listening wake detector.
    {OFFLINE_INTENT_WAKE, "你好炬航助手", "ni hao ju hang zhu shou"},
    {OFFLINE_INTENT_WAKE, "炬航助手", "ju hang zhu shou"},
    {OFFLINE_INTENT_HEADLAMP_ON, "打开头灯", "da kai tou deng"},
    {OFFLINE_INTENT_HEADLAMP_ON, "开灯", "kai deng"},
    {OFFLINE_INTENT_HEADLAMP_ON, "头灯打开", "tou deng da kai"},
    {OFFLINE_INTENT_HEADLAMP_ON, "打开照明", "da kai zhao ming"},
    {OFFLINE_INTENT_HEADLAMP_OFF, "关闭头灯", "guan bi tou deng"},
    {OFFLINE_INTENT_HEADLAMP_OFF, "关灯", "guan deng"},
    {OFFLINE_INTENT_HEADLAMP_OFF, "头灯关闭", "tou deng guan bi"},
    {OFFLINE_INTENT_HEADLAMP_OFF, "关闭照明", "guan bi zhao ming"},
    {OFFLINE_INTENT_WARNING_LIGHT_ON, "打开警示灯", "da kai jing shi deng"},
    {OFFLINE_INTENT_WARNING_LIGHT_ON, "开启警示灯", "kai qi jing shi deng"},
    {OFFLINE_INTENT_WARNING_LIGHT_ON, "打开警示", "da kai jing shi"},
    {OFFLINE_INTENT_WARNING_LIGHT_OFF, "关闭警示灯", "guan bi jing shi deng"},
    {OFFLINE_INTENT_WARNING_LIGHT_OFF, "关闭警示", "guan bi jing shi"},
    // "寻援广播" remains as a backwards-compatible alias. The implementation
    // is a wearer-recorded custom broadcast, so the primary phrases below use
    // the neutral "广播" wording.
    {OFFLINE_INTENT_BROADCAST_START, "开启寻援广播", "kai qi xun yuan guang bo"},
    {OFFLINE_INTENT_BROADCAST_START, "开启广播", "kai qi guang bo"},
    {OFFLINE_INTENT_BROADCAST_START, "开始广播", "kai shi guang bo"},
    {OFFLINE_INTENT_BROADCAST_START, "播放广播", "bo fang guang bo"},
    {OFFLINE_INTENT_BROADCAST_START, "播放录音", "bo fang lu yin"},
    {OFFLINE_INTENT_BROADCAST_STOP, "停止寻援广播", "ting zhi xun yuan guang bo"},
    {OFFLINE_INTENT_BROADCAST_STOP, "停止广播", "ting zhi guang bo"},
    {OFFLINE_INTENT_BROADCAST_STOP, "暂停广播", "zan ting guang bo"},
    {OFFLINE_INTENT_BROADCAST_STOP, "关闭广播", "guan bi guang bo"},
    {OFFLINE_INTENT_BROADCAST_RECORD, "录制寻援广播", "lu zhi xun yuan guang bo"},
    {OFFLINE_INTENT_BROADCAST_RECORD, "录制广播", "lu zhi guang bo"},
    {OFFLINE_INTENT_BROADCAST_RECORD, "录一段广播", "lu yi duan guang bo"},
    {OFFLINE_INTENT_BROADCAST_RECORD, "重新录制", "chong xin lu zhi"},
    {OFFLINE_INTENT_BROADCAST_CLEAR, "清除寻援广播", "qing chu xun yuan guang bo"},
    {OFFLINE_INTENT_BROADCAST_CLEAR, "清除广播", "qing chu guang bo"},
    {OFFLINE_INTENT_BROADCAST_CLEAR, "删除广播", "shan chu guang bo"},
    // This is intentionally a local-only, reversible visibility scene. It is
    // deliberately independent from the custom broadcast and all SOS flows.
    {OFFLINE_INTENT_NIGHT_WORK_ON, "开始夜间作业", "kai shi ye jian zuo ye"},
    {OFFLINE_INTENT_NIGHT_WORK_ON, "进入夜间作业", "jin ru ye jian zuo ye"},
    {OFFLINE_INTENT_NIGHT_WORK_OFF, "结束夜间作业", "jie shu ye jian zuo ye"},
    {OFFLINE_INTENT_NIGHT_WORK_OFF, "退出夜间作业", "tui chu ye jian zuo ye"},
    {OFFLINE_INTENT_DISTRESS_REQUEST, "紧急求援", "jin ji qiu yuan"},
    {OFFLINE_INTENT_DISTRESS_REQUEST, "请求救援", "qing qiu jiu yuan"},
    {OFFLINE_INTENT_DISTRESS_REQUEST, "救命", "jiu ming"},
    // Variants so a wearer asking for help ("需要帮助") is recognized even when
    // the mn6 model hears the phrase slightly differently. In the fall
    // confirmation any recognized non-"安全" phrase already reports.
    {OFFLINE_INTENT_DISTRESS_REQUEST, "需要帮忙", "xu yao bang mang"},
    {OFFLINE_INTENT_DISTRESS_REQUEST, "请求帮助", "qing qiu bang zhu"},
    // "确认求援" is kept for the existing voice-distress flow (请说确认求援);
    // "需要帮助" is the unambiguous danger-confirmation phrase for the fall
    // flow. The bare "确认" is intentionally NOT a command: it is ambiguous
    // between confirming danger and confirming safety.
    {OFFLINE_INTENT_DISTRESS_CONFIRM, "确认求援", "que ren qiu yuan"},
    {OFFLINE_INTENT_DISTRESS_CONFIRM, "需要帮助", "xu yao bang zhu"},
    {OFFLINE_INTENT_FALL_SAFE, "我没事", "wo mei shi"},
    {OFFLINE_INTENT_FALL_SAFE, "安全", "an quan"},
    {OFFLINE_INTENT_FALL_SAFE, "没事", "mei shi"},
    {OFFLINE_INTENT_FALL_SAFE, "取消", "qu xiao"},
    {OFFLINE_INTENT_DEVICE_STATUS, "报告设备状态", "bao gao she bei zhuang tai"},
    {OFFLINE_INTENT_DEVICE_STATUS, "设备状态", "she bei zhuang tai"},
    {OFFLINE_INTENT_DEVICE_STATUS, "检查设备", "jian cha she bei"},
    {OFFLINE_INTENT_DEVICE_STATUS, "查看状态", "cha kan zhuang tai"},
};

const char *offline_commands_name(offline_intent_t intent) {
    switch (intent) {
        case OFFLINE_INTENT_WAKE: return "wake";
        case OFFLINE_INTENT_HEADLAMP_ON: return "headlamp_on";
        case OFFLINE_INTENT_HEADLAMP_OFF: return "headlamp_off";
        case OFFLINE_INTENT_WARNING_LIGHT_ON: return "warning_light_on";
        case OFFLINE_INTENT_WARNING_LIGHT_OFF: return "warning_light_off";
        case OFFLINE_INTENT_BROADCAST_START: return "broadcast_start";
        case OFFLINE_INTENT_BROADCAST_STOP: return "broadcast_stop";
        case OFFLINE_INTENT_BROADCAST_RECORD: return "broadcast_record";
        case OFFLINE_INTENT_BROADCAST_CLEAR: return "broadcast_clear";
        case OFFLINE_INTENT_NIGHT_WORK_ON: return "night_work_on";
        case OFFLINE_INTENT_NIGHT_WORK_OFF: return "night_work_off";
        case OFFLINE_INTENT_DISTRESS_REQUEST: return "distress_request";
        case OFFLINE_INTENT_DISTRESS_CONFIRM: return "distress_confirm";
        case OFFLINE_INTENT_FALL_SAFE: return "fall_safe";
        case OFFLINE_INTENT_DEVICE_STATUS: return "device_status";
        default: return "none";
    }
}

static bool register_commands(void) {
    if (esp_mn_commands_alloc(s_multinet, s_model_data) != ESP_OK) {
        ESP_LOGE(TAG, "Could not allocate the MultiNet command list.");
        return false;
    }

    for (size_t index = 0; index < sizeof(k_commands) / sizeof(k_commands[0]); ++index) {
        const command_phrase_t *command = &k_commands[index];
        // The mn6 FST is built from the phrase's string field, which the
        // wakeword-demo stored as pinyin (esp_mn_commands_add). So both the
        // grapheme string and the phonemes are the pinyin here. phoneme_add
        // bypasses the English flite_g2p that esp_mn_commands_add routes
        // through in the Arduino build.
        if (esp_mn_commands_phoneme_add(command->intent, command->pinyin,
                                        command->pinyin) != ESP_OK) {
            ESP_LOGE(TAG, "Could not add command: %s (%s)",
                     command->pinyin, command->pinyin);
            return false;
        }
    }

    esp_mn_error_t *errors = esp_mn_commands_update();
    if (errors != NULL && errors->num > 0) {
        ESP_LOGE(TAG, "%d command phrases were rejected by MultiNet.", errors->num);
        for (int index = 0; index < errors->num; ++index) {
            ESP_LOGE(TAG, "Rejected phrase: %s", errors->phrases[index]->string);
        }
        return false;
    }

    s_multinet->print_active_speech_commands(s_model_data);
    return true;
}

bool offline_commands_init(srmodel_list_t *models) {
    char *model_name = esp_srmodel_filter(models, ESP_MN_PREFIX, ESP_MN_CHINESE);
    if (model_name == NULL) {
        ESP_LOGE(TAG, "No Chinese MultiNet model was found in the model partition.");
        return false;
    }

    s_multinet = esp_mn_handle_from_name(model_name);
    if (s_multinet == NULL) {
        ESP_LOGE(TAG, "Could not get MultiNet interface for: %s", model_name);
        return false;
    }

    // The detection window is larger than the offline listen window so that
    // an online user can still trigger a fixed command partway through the
    // 3 s cloud recording.
    s_model_data = s_multinet->create(model_name, MULTINET_LISTEN_MS);
    if (s_model_data == NULL) {
        ESP_LOGE(TAG, "Could not start MultiNet: %s", model_name);
        return false;
    }

    if (!register_commands()) {
        return false;
    }

    s_chunk_size = s_multinet->get_samp_chunksize(s_model_data);
    if (s_chunk_size <= 0) {
        ESP_LOGE(TAG, "Unexpected MultiNet frame size: %d", s_chunk_size);
        return false;
    }

    s_raw_frame = (int16_t *)calloc(s_chunk_size, sizeof(int16_t));
    if (s_raw_frame == NULL) {
        ESP_LOGE(TAG, "Not enough memory for the MultiNet audio buffer.");
        return false;
    }

    s_ready = true;
    ESP_LOGI(TAG, "Offline MultiNet ready: %s, frame=%d, window=%d ms.",
             model_name, s_chunk_size, MULTINET_LISTEN_MS);
    return true;
}

bool offline_commands_raw_begin(void) {
    if (!s_ready) {
        return false;
    }
    s_multinet->clean(s_model_data);
    s_raw_frame_samples = 0;
    return true;
}

offline_intent_t offline_commands_detect_raw(int16_t *pcm, size_t samples) {
    if (!s_ready) {
        return OFFLINE_INTENT_NONE;
    }

    size_t index = 0;
    while (index < samples) {
        const size_t space = (size_t)s_chunk_size - s_raw_frame_samples;
        const size_t take = (samples - index < space) ? samples - index : space;
        memcpy(s_raw_frame + s_raw_frame_samples, pcm + index, take * sizeof(int16_t));
        s_raw_frame_samples += take;
        index += take;

        if (s_raw_frame_samples == (size_t)s_chunk_size) {
            s_raw_frame_samples = 0;
            const esp_mn_state_t state = s_multinet->detect(s_model_data, s_raw_frame);
            if (state == ESP_MN_STATE_TIMEOUT) {
                // The detection window expired. Restart it so continuous wake
                // listening never gets stuck after a silent period.
                s_multinet->clean(s_model_data);
                return OFFLINE_INTENT_NONE;
            }
            if (state == ESP_MN_STATE_DETECTED) {
                esp_mn_results_t *results = s_multinet->get_results(s_model_data);
                if (results != NULL && results->num > 0) {
                    // Log every candidate regardless of confidence so a test
                    // reveals whether the phrase is detected at a low
                    // probability (threshold too high) or not at all.
                    // Serial.printf so it is visible even when ESP_LOG_INFO
                    // is filtered by the Arduino core's default log level.
                    Serial.printf("[cand] phrase=%s prob=%.3f id=%d\n",
                                  results->string, results->prob[0],
                                  results->command_id[0]);
                    const offline_intent_t intent =
                        (offline_intent_t)results->command_id[0];
                    // Wake stays at the higher bar; action commands use the
                    // lower bar; the distress confirm is accepted lowest.
                    float required = COMMAND_CONFIDENCE;
                    if (intent == OFFLINE_INTENT_WAKE) {
                        required = WAKE_CONFIDENCE;
                    } else if (intent == OFFLINE_INTENT_DISTRESS_CONFIRM ||
                               intent == OFFLINE_INTENT_FALL_SAFE) {
                        required = DISTRESS_CONFIRM_CONFIDENCE;
                    }
                    if (results->prob[0] >= required) {
                        ESP_LOGI(TAG, "Offline command: %s",
                                 offline_commands_name(intent));
                        return intent;
                    }
                }
            }
        }
    }
    return OFFLINE_INTENT_NONE;
}

offline_intent_t offline_commands_listen_raw(void) {
    return offline_commands_listen_raw_ms(COMMAND_LISTEN_MS);
}

offline_intent_t offline_commands_listen_raw_ms(uint32_t ms) {
    if (!offline_commands_raw_begin()) {
        return OFFLINE_INTENT_NONE;
    }

    const int64_t deadline_us = esp_timer_get_time() + (int64_t)ms * 1000LL;
    ESP_LOGI(TAG, "Listening for an offline rescue command for %u ms.", (unsigned)ms);

    int32_t raw[160];
    int16_t pcm[160];
    while (esp_timer_get_time() < deadline_us) {
        size_t bytes_read = 0;
        if (!micReadRawSamples(raw, 160, &bytes_read, 250) ||
            bytes_read != sizeof(raw)) {
            continue;
        }
        for (int index = 0; index < 160; ++index) {
            // INMP441 samples are 24-bit, left-aligned in a 32-bit I2S word.
            // Use the top 16 bits rather than >>14: the wider shift pushes
            // loud speech past full scale and clips the waveform, which makes
            // the sensitive MultiNet recognizer miss every command.
            pcm[index] = (int16_t)(raw[index] >> 16);
        }
        const offline_intent_t intent = offline_commands_detect_raw(pcm, 160);
        if (intent != OFFLINE_INTENT_NONE) {
            return intent;
        }
    }

    ESP_LOGI(TAG, "No offline command recognized in this voice session.");
    return OFFLINE_INTENT_NONE;
}

typedef struct {
    offline_intent_t intent;
    const char *hanzi;
} transcript_phrase_t;

// Chinese phrases used to match a cloud ASR transcript. Order matters: longer
// phrases first so a substring like "开灯" never shadows "关闭头灯".
static const transcript_phrase_t k_transcripts[] = {
    // Longer phrases first: a substring like "开灯" must not shadow "关闭头灯".
    {OFFLINE_INTENT_NIGHT_WORK_ON, "开始夜间作业"},
    {OFFLINE_INTENT_NIGHT_WORK_ON, "进入夜间作业"},
    {OFFLINE_INTENT_NIGHT_WORK_OFF, "结束夜间作业"},
    {OFFLINE_INTENT_NIGHT_WORK_OFF, "退出夜间作业"},
    {OFFLINE_INTENT_HEADLAMP_ON, "打开头灯"},
    {OFFLINE_INTENT_HEADLAMP_ON, "头灯打开"},
    {OFFLINE_INTENT_HEADLAMP_ON, "打开照明"},
    {OFFLINE_INTENT_HEADLAMP_OFF, "关闭头灯"},
    {OFFLINE_INTENT_HEADLAMP_OFF, "头灯关闭"},
    {OFFLINE_INTENT_HEADLAMP_OFF, "关闭照明"},
    {OFFLINE_INTENT_WARNING_LIGHT_ON, "打开警示灯"},
    {OFFLINE_INTENT_WARNING_LIGHT_ON, "开启警示灯"},
    {OFFLINE_INTENT_WARNING_LIGHT_ON, "打开警示"},
    {OFFLINE_INTENT_WARNING_LIGHT_OFF, "关闭警示灯"},
    {OFFLINE_INTENT_WARNING_LIGHT_OFF, "关闭警示"},
    {OFFLINE_INTENT_BROADCAST_START, "开启寻援广播"},
    {OFFLINE_INTENT_BROADCAST_START, "开启寻缘广播"},
    {OFFLINE_INTENT_BROADCAST_START, "开启广播"},
    {OFFLINE_INTENT_BROADCAST_START, "开始广播"},
    {OFFLINE_INTENT_BROADCAST_START, "播放广播"},
    {OFFLINE_INTENT_BROADCAST_START, "播放录音"},
    {OFFLINE_INTENT_BROADCAST_STOP, "停止寻援广播"},
    {OFFLINE_INTENT_BROADCAST_STOP, "停止寻缘广播"},
    {OFFLINE_INTENT_BROADCAST_STOP, "停止广播"},
    {OFFLINE_INTENT_BROADCAST_STOP, "暂停广播"},
    {OFFLINE_INTENT_BROADCAST_STOP, "关闭广播"},
    {OFFLINE_INTENT_BROADCAST_RECORD, "录制寻援广播"},
    {OFFLINE_INTENT_BROADCAST_RECORD, "录制寻缘广播"},
    {OFFLINE_INTENT_BROADCAST_RECORD, "录制广播"},
    {OFFLINE_INTENT_BROADCAST_RECORD, "录一段广播"},
    {OFFLINE_INTENT_BROADCAST_RECORD, "重新录制"},
    {OFFLINE_INTENT_BROADCAST_CLEAR, "清除寻援广播"},
    {OFFLINE_INTENT_BROADCAST_CLEAR, "清除寻缘广播"},
    {OFFLINE_INTENT_BROADCAST_CLEAR, "清除广播"},
    {OFFLINE_INTENT_BROADCAST_CLEAR, "删除广播"},
    {OFFLINE_INTENT_DISTRESS_REQUEST, "紧急求援"},
    {OFFLINE_INTENT_DISTRESS_REQUEST, "请求救援"},
    {OFFLINE_INTENT_DISTRESS_REQUEST, "救命"},
    {OFFLINE_INTENT_DISTRESS_REQUEST, "需要帮忙"},
    {OFFLINE_INTENT_DISTRESS_REQUEST, "请求帮助"},
    {OFFLINE_INTENT_DISTRESS_CONFIRM, "确认求援"},
    {OFFLINE_INTENT_DISTRESS_CONFIRM, "需要帮助"},
    {OFFLINE_INTENT_FALL_SAFE, "我没事"},
    {OFFLINE_INTENT_FALL_SAFE, "安全"},
    {OFFLINE_INTENT_FALL_SAFE, "没事"},
    {OFFLINE_INTENT_FALL_SAFE, "取消"},
    {OFFLINE_INTENT_DEVICE_STATUS, "报告设备状态"},
    {OFFLINE_INTENT_DEVICE_STATUS, "设备状态"},
    {OFFLINE_INTENT_DEVICE_STATUS, "检查设备"},
    {OFFLINE_INTENT_DEVICE_STATUS, "查看状态"},
    {OFFLINE_INTENT_HEADLAMP_ON, "开灯"},
    {OFFLINE_INTENT_HEADLAMP_OFF, "关灯"},
};

offline_intent_t offline_commands_match_transcript(const char *transcript) {
    if (transcript == NULL) {
        return OFFLINE_INTENT_NONE;
    }
    for (size_t index = 0; index < sizeof(k_transcripts) / sizeof(k_transcripts[0]); ++index) {
        if (strstr(transcript, k_transcripts[index].hanzi) != NULL) {
            ESP_LOGI(TAG, "Transcript matched command: %s -> %s",
                     k_transcripts[index].hanzi,
                     offline_commands_name(k_transcripts[index].intent));
            return k_transcripts[index].intent;
        }
    }
    return OFFLINE_INTENT_NONE;
}

bool offline_commands_is_ready(void) {
    return s_ready;
}

int offline_commands_frame_size(void) {
    return s_chunk_size;
}
