// Ported unchanged from wakeword-demo/main/voice_controller.c. All module
// dependencies (helmet_actions, device_status, broadcast, rescue_event,
// voice_turn) are provided by the ported src/voice/ files.
#include "voice_controller.h"

#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "offline_commands.h"
#include "helmet_actions.h"
#include "device_status.h"
#include "broadcast.h"
#include "local_tts.h"
#include "rescue_event.h"
#include "voice_turn.h"

static const char *TAG = "voice_controller";
static voice_state_t s_state = VOICE_STATE_IDLE;

// How long the fall confirmation waits for a "安全"/"需要帮助" reply before
// timing out and reporting. Kept as a #define here (not in config.h) because
// this is a C file and config.h uses C++ constexpr. The window starts when the
// prompt finishes playing, so the wearer gets the full window to answer.
#define FALL_CONFIRM_WINDOW_MS 8000UL

// Set when a confirmed fall must be reported; consumed by the main loop so the
// PubSubClient publish never races with mqttClient.loop().
static volatile bool s_fall_mqtt_pending = false;
// Confirmation-window state, driven by the voice wake task's detection loop.
static int64_t s_fall_deadline_us = 0;

static const char *state_name(voice_state_t state) {
    switch (state) {
        case VOICE_STATE_IDLE: return "idle";
        case VOICE_STATE_COMMAND_LISTEN: return "command_listen";
        case VOICE_STATE_CLOUD_TURN: return "cloud_turn";
        case VOICE_STATE_BROADCAST_RECORDING: return "broadcast_recording";
        case VOICE_STATE_BROADCASTING: return "broadcasting";
        case VOICE_STATE_SELF_DISTRESS_CONFIRM: return "self_distress_confirm";
        case VOICE_STATE_FALL_CONFIRM: return "fall_confirm";
        default: return "unknown";
    }
}

static void transition_to(voice_state_t next, const char *reason) {
    ESP_LOGI(TAG, "Voice state: %s -> %s (%s)",
             state_name(s_state), state_name(next), reason);
    s_state = next;
}

void voice_controller_init(void) {
    s_state = VOICE_STATE_IDLE;
    helmet_actions_init();
    ESP_LOGI(TAG, "Voice controller ready.");
}

voice_state_t voice_controller_get_state(void) {
    return s_state;
}

bool voice_controller_can_wake_listen(void) {
    // The broadcast runs in the background, so waking during it is allowed so
    // the wearer can stop it or issue another command.
    return s_state == VOICE_STATE_IDLE || s_state == VOICE_STATE_BROADCASTING;
}

// Gives spoken feedback for a completed command. Prefer the offline clips:
// they are instant and network-independent, and the user judged the µ-law
// quality close enough to skip the ~2 s cloud-TTS wait. Cloud TTS is the
// fallback only for phrases that have no clip.
static void speakFeedback(const char* text) {
    if (!speakLocal(text)) {
        speak_text_via_cloud(text);
    }
}

// Executes an intent and returns the voice state to enter afterwards. Most
// actions settle back to IDLE; starting a broadcast stays in BROADCASTING.
static voice_state_t route_offline_intent(offline_intent_t intent) {
    switch (intent) {
        case OFFLINE_INTENT_WAKE:
            // The wake phrase can be re-detected inside a command window right
            // after a wake; ignore it rather than acting on it.
            break;
        case OFFLINE_INTENT_HEADLAMP_ON:
            helmet_actions_set_headlamp(true);
            play_headlamp_on_cue();
            speakFeedback("头灯已打开");
            break;
        case OFFLINE_INTENT_HEADLAMP_OFF:
            helmet_actions_set_headlamp(false);
            play_headlamp_off_cue();
            speakFeedback("头灯已关闭");
            break;
        case OFFLINE_INTENT_WARNING_LIGHT_ON:
            helmet_actions_set_warning_light(true);
            speakFeedback("警示灯已打开");
            break;
        case OFFLINE_INTENT_WARNING_LIGHT_OFF:
            helmet_actions_set_warning_light(false);
            speakFeedback("警示灯已关闭");
            break;
        case OFFLINE_INTENT_NIGHT_WORK_ON:
            // A deliberate, local-only visibility scene. The custom broadcast
            // remains completely untouched: its content and playback are the
            // wearer's choice, not a side effect of a lighting command.
            helmet_actions_set_headlamp(true);
            helmet_actions_set_warning_light(true);
            // Reuse existing clips rather than adding a scene-specific voice
            // file: the app partition is intentionally kept lean.
            speakFeedback("头灯已打开");
            speakFeedback("警示灯已打开");
            break;
        case OFFLINE_INTENT_NIGHT_WORK_OFF:
            helmet_actions_set_headlamp(false);
            helmet_actions_set_warning_light(false);
            speakFeedback("头灯已关闭");
            speakFeedback("警示灯已关闭");
            break;
        case OFFLINE_INTENT_DEVICE_STATUS:
            device_status_speak();
            break;
        case OFFLINE_INTENT_BROADCAST_START:
            if (broadcast_start()) {
                speakFeedback("开始广播");
                return VOICE_STATE_BROADCASTING;
            }
            ESP_LOGW(TAG, "No broadcast recording yet; nothing to play.");
            play_pending_module_cue();
            speakFeedback("还没有录音");
            break;
        case OFFLINE_INTENT_BROADCAST_STOP:
            broadcast_stop();
            play_headlamp_off_cue();
            speakFeedback("广播已停止");
            break;
        case OFFLINE_INTENT_BROADCAST_RECORD:
            play_broadcast_record_cue();
            speakFeedback("开始录音，请讲话");
            if (broadcast_record(8)) {
                play_broadcast_saved_cue();
                speakFeedback("录音已保存");
            } else {
                play_cloud_failure_cue();
            }
            break;
        case OFFLINE_INTENT_BROADCAST_CLEAR:
            broadcast_clear();
            play_headlamp_off_cue();
            speakFeedback("广播已清除");
            break;
        case OFFLINE_INTENT_DISTRESS_REQUEST:
            // Two-step flow to prevent accidental distress triggers.
            play_broadcast_record_cue();
            speakFeedback("即将发送紧急求援，请说确认求援");
            if (offline_commands_listen_raw_ms(4000) == OFFLINE_INTENT_DISTRESS_CONFIRM) {
                ESP_LOGW(TAG, "Distress confirmed; executing.");
                helmet_actions_set_emergency_light(true);
                rescue_event_report("distress");
                play_distress_alarm();
                speakFeedback("紧急求援已发送");
                // No auto broadcast: it is an independent wearer-recorded
                // capability, not owned by the distress flow.
            } else {
                ESP_LOGW(TAG, "Distress not confirmed; cancelled.");
                play_status_offline_cue();
                speakFeedback("求援已取消");
            }
            break;
        case OFFLINE_INTENT_DISTRESS_CONFIRM:
            // Only meaningful inside the confirmation flow above.
            ESP_LOGW(TAG, "Distress confirm without a pending request; ignored.");
            break;
        default:
            break;
    }
    ESP_LOGI(TAG, "Offline intent completed: %s", offline_commands_name(intent));
    return VOICE_STATE_IDLE;
}

void voice_controller_handle_wake(void) {
    if (!voice_controller_can_wake_listen()) {
        ESP_LOGW(TAG, "Wake ignored while voice state is %s.", state_name(s_state));
        return;
    }

    if (is_voice_network_ready()) {
        // Online: natural free-form chat, straight to recording. Fixed
        // commands are still recognized during the same recording and
        // executed locally without waiting for the cloud.
        transition_to(VOICE_STATE_CLOUD_TURN, "cloud_direct");
        offline_intent_t intent = OFFLINE_INTENT_NONE;
        const bool completed = start_cloud_voice_turn(&intent);
        if (intent == OFFLINE_INTENT_WAKE || intent == OFFLINE_INTENT_FALL_SAFE) {
            transition_to(VOICE_STATE_IDLE, "cloud_wait_cancelled_by_wake");
            play_broadcast_saved_cue();
            return;
        }
        if (intent != OFFLINE_INTENT_NONE) {
            const voice_state_t next = route_offline_intent(intent);
            transition_to(next, "offline_command_completed");
            return;
        }
        transition_to(VOICE_STATE_IDLE, completed ? "cloud_completed" : "cloud_failed");
        if (!completed) {
            play_cloud_failure_cue();
        }
        return;
    }

    // Offline: only the fixed command set, through a short listening window.
    transition_to(VOICE_STATE_COMMAND_LISTEN, "wake_word");
    const offline_intent_t intent = offline_commands_listen_raw();
    if (intent != OFFLINE_INTENT_NONE) {
        const voice_state_t next = route_offline_intent(intent);
        transition_to(next, "offline_command_completed");
        return;
    }

    ESP_LOGW(TAG, "Offline and no command recognized; nothing to do.");
    play_status_offline_cue();
    transition_to(VOICE_STATE_IDLE, "offline_no_command");
}

// The prompt is played on its OWN task so it never blocks the wake task's
// microphone feeding. A blocking prompt starves the mic (its tiny DMA buffer
// overflows within ~32 ms) and the wearer's immediate "安全" spoken while the
// prompt plays is lost — this made the confirmation miss the answer three
// times in a row on the bench.
#define FALL_PROMPT_STACK 16384

static void fallPromptTask(void *argument) {
    (void)argument;
    if (!speakLocal("疑似跌倒，请说安全或需要帮助")) {
        // Offline: play the pre-generated offline prompt clip (voice_clips.cpp)
        // instead of the plain alarm cue, so the wearer hears what to answer.
        // Keep the offline clip short (~3 s) so it does not eat the window.
        if (!speak_text_via_cloud("疑似跌倒，请说安全或需要帮助")) {
            printf("[fall] no offline clip; playing alarm cue\n");
            play_distress_alarm();
        }
    }
    // The 8 s countdown starts only AFTER the prompt finishes, so the wearer
    // gets the full window to answer (a prompt that plays inside the window
    // masks a quick "安全" and ate the countdown).
    s_fall_deadline_us = esp_timer_get_time() +
                         (int64_t)FALL_CONFIRM_WINDOW_MS * 1000LL;
    printf("[fall] listening %lu ms for 安全/需要帮助\n",
           (unsigned long)FALL_CONFIRM_WINDOW_MS);
    vTaskDelete(NULL);
}

bool voice_controller_fall_confirm_active(void) {
    return s_state == VOICE_STATE_FALL_CONFIRM;
}

bool voice_controller_fall_confirm_armed(void) {
    // Countdown running = prompt finished playing. MultiNet must not be fed
    // before this, or the prompt's own "安全"/"需要帮助" words are recognized
    // from the speaker audio and the helmet cancels/reports itself.
    return s_state == VOICE_STATE_FALL_CONFIRM && s_fall_deadline_us != 0;
}

void voice_controller_begin_fall_confirm(void) {
    if (!voice_controller_can_wake_listen()) {
        printf("[fall] begin skipped: voice state=%s\n", state_name(s_state));
        return;
    }
    transition_to(VOICE_STATE_FALL_CONFIRM, "fall_detected");
    // Deadline is set by fallPromptTask once the prompt finishes (0 = not yet
    // armed, so poll_fall_confirm must not time out before the prompt plays).
    s_fall_deadline_us = 0;
    printf("[fall] confirmation window opened (prompt first, then %lu ms)\n",
           (unsigned long)FALL_CONFIRM_WINDOW_MS);
    if (xTaskCreate(fallPromptTask, "fall_prompt", FALL_PROMPT_STACK, NULL, 2,
                    NULL) != pdPASS) {
        printf("[fall] prompt task creation failed; arming window directly\n");
        s_fall_deadline_us = esp_timer_get_time() +
                             (int64_t)FALL_CONFIRM_WINDOW_MS * 1000LL;
    }
}

static void fall_report(void) {
    // "需要帮助/救命/求援", an unrelated phrase, or a timeout all report: an
    // unresponsive (injured) wearer is the worst case, so only an explicit
    // "安全" stands down.
    printf("[fall] reporting (confirmed or timeout)\n");
    helmet_actions_set_emergency_light(true);
    s_fall_mqtt_pending = true;  // main loop publishes MQTT
    play_distress_alarm();
}

static void fall_cancel(void) {
    // Explicit "安全/取消/我没事": the wearer is fine. Bright rising success
    // cue — the old status_offline cue was a descending "failure" tone that
    // made a successful cancel sound like an error.
    printf("[fall] wearer safe; report cancelled\n");
    helmet_actions_set_emergency_light(false);
    play_broadcast_saved_cue();
}

bool voice_controller_poll_fall_confirm(offline_intent_t intent) {
    if (!voice_controller_fall_confirm_active()) return false;

    // The prompt runs on its own task; here we only judge the detected intent
    // and the deadline. Checking intent before the deadline means a "安全" that
    // finishes recognizing just after the window still cancels.
    if (intent == OFFLINE_INTENT_FALL_SAFE) {
        fall_cancel();
        transition_to(VOICE_STATE_IDLE, "fall_cancelled");
        return true;
    }
    // Any recognized phrase that is not "安全" counts as a danger response:
    // "需要帮助", "救命", or even a phrase MultiNet mis-recognized. Reporting is
    // the safe default — only an explicit "安全" stands down. (Previously only
    // DISTRESS_CONFIRM/REQUEST reported, so an unrecognized "需要帮助" just
    // waited out the whole window.)
    if (intent != OFFLINE_INTENT_NONE) {
        fall_report();
        transition_to(VOICE_STATE_IDLE, "fall_confirmed");
        return true;
    }
    // 0 = the prompt is still playing; do not time out until it arms the window.
    if (s_fall_deadline_us != 0 && esp_timer_get_time() >= s_fall_deadline_us) {
        fall_report();
        transition_to(VOICE_STATE_IDLE, "fall_timeout");
        return true;
    }
    return false;  // keep waiting for the wearer
}

bool voice_controller_consume_fall_report(void) {
    const bool value = s_fall_mqtt_pending;
    s_fall_mqtt_pending = false;
    return value;
}
