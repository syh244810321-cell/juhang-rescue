#include "device_status.h"

#include <stdio.h>

#include "esp_log.h"

#include "helmet_actions.h"
#include "local_tts.h"
#include "offline_commands.h"
#include "voice_turn.h"

static const char *TAG = "device_status";

// The offline voice path is a fixed-clip player, not a TTS engine. Build the
// status response from three short clips instead of asking speakLocal() to
// find a clip for a dynamically formatted sentence.
static bool speak_offline_status(bool headlamp_on, bool network_ready,
                                 bool voice_ready) {
    const char *headlamp = headlamp_on ? "头灯已打开" : "头灯已关闭";
    const char *network = network_ready ? "网络已连接" : "网络未连接";
    const char *voice = voice_ready ? "离线语音正常" : "离线语音未就绪";

    return speakLocal(headlamp) && speakLocal(network) && speakLocal(voice);
}

bool device_status_speak(void) {
    const bool headlamp_on = helmet_actions_headlamp_is_on();
    const bool network_ready = is_voice_network_ready();
    const bool voice_ready = offline_commands_is_ready();
    const char *headlamp = headlamp_on ? "已开启" : "已关闭";
    const char *network = network_ready ? "已连接" : "未连接";
    const char *voice = voice_ready ? "正常" : "离线语音模块未就绪";

    char sentence[128];
    snprintf(sentence, sizeof(sentence), "头灯%s，网络%s，语音系统%s。",
             headlamp, network, voice);
    ESP_LOGI(TAG, "Device status: %s", sentence);

    if (network_ready) {
        if (speak_text_via_cloud(sentence)) {
            return true;
        }
    }

    if (speak_offline_status(headlamp_on, network_ready, voice_ready)) {
        return true;
    }

    ESP_LOGW(TAG, "No complete fixed-clip status response; playing local cue.");
    play_status_offline_cue();
    return false;
}
