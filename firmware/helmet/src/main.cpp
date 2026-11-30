#include <Arduino.h>

#include "config.h"
#include "audio_output.h"
#include "edge_media.h"
#include "cloud_relay.h"
#include "device_reporting.h"
#include "ct511n.h"
#include "events.h"
#include "fall_detector.h"
#include "headlamp.h"
#include "light_sensor.h"
#include "microphone.h"
#include "mqtt_client.h"
#include "mqtt_secrets.h"
#include "mpu6050.h"
#include "helmet_network.h"
#include "tft_display.h"
#include "sos.h"
#include "signal_strip.h"

#include "esp_log.h"

#include "voice/broadcast.h"
#include "voice/device_status.h"
#include "voice/local_tts.h"
#include "voice/rescue_event.h"
#include "voice/voice_controller.h"
#include "voice/voice_turn.h"
#include "voice/voice_wake.h"

namespace {
RescueEvent currentEvent = RescueEvent::Normal;

// Fallback telemetry cadence when CT511N 4G GNSS uplink is disabled.
constexpr unsigned long kTelemetryIntervalMs = 15000;
unsigned long lastTelemetryMs = 0;

// Short OLED status label derived from the current rescue event.
const char* oledStatusText() {
  switch (currentEvent) {
    case RescueEvent::Sos: return "SOS!";
    case RescueEvent::HeadAbnormal: return "FALL/HEAD";
    case RescueEvent::ObstacleNear: return "OBSTACLE";
    default: return "NORMAL";
  }
}

void applyEvent(RescueEvent event) {
  currentEvent = event;
  publishEvent(event);

  switch (event) {
    case RescueEvent::ObstacleNear:
      setSignalStripWarning(true);
      break;
    case RescueEvent::HeadAbnormal:
    case RescueEvent::Sos:
      setSignalStripEmergency(true);
      if (event == RescueEvent::Sos) publishMqttSos("button");
      // Alarm cue then the offline clip "即将发送SOS求救" (works offline; cloud
      // fallback if the clip ever fails).
      play_distress_alarm();
      if (!speakLocal("即将发送SOS求救")) {
        queueGuidance("即将发送SOS求救");
      }
      break;
    default:
      setSignalStripEmergency(false);
      break;
  }
}

void handleSerialSimulation() {
  if (!Serial.available()) return;

  switch (Serial.read()) {
    case 's': applyEvent(RescueEvent::Sos); break;
    case 'h': applyEvent(RescueEvent::HeadAbnormal); break;
    case 'o': applyEvent(RescueEvent::ObstacleNear); break;
    case 'n': applyEvent(RescueEvent::Normal); break;
    case '1': setHeadlampMode(HeadlampMode::ForceOn); break;
    case '0': setHeadlampMode(HeadlampMode::ForceOff); break;
    case 'a': setHeadlampMode(HeadlampMode::Auto); break;
    case 'y': setSignalStripWarning(true); break;
    case 'x': setSignalStripWarning(false); break;
    case 'l': runSignalStripSelfTest(); break;
    case 'p': playAudioTestTone(); break;
    case 'r': playAudio24kTestTone(); break;
    case 'm': toggleMicrophoneTelemetry(); break;
    case 'c': checkCloudRelayHealth(); break;
    case 'q': requestCloudTextTurn(); break;
    case 'v': requestCloudVoiceTurn(); break;
    case 't':
      broadcast_stop();
      requestCloudMicrophoneTurn();
      break;
    case 'w':
      Serial.printf("voice_state=%d broadcast_active=%d broadcast_recorded=%d free_heap=%u\n",
                    static_cast<int>(voice_controller_get_state()),
                    broadcast_is_active() ? 1 : 0,
                    broadcast_has_recording() ? 1 : 0,
                    static_cast<unsigned>(ESP.getFreeHeap()));
      break;
    case 'u': device_status_speak(); break;
    case 'b':
      if (broadcast_has_recording() && !broadcast_is_active()) {
        broadcast_start();
      } else {
        broadcast_stop();
      }
      break;
    case 'd': rescue_event_report("discovery"); break;
    case 'f':
      // Bench-test hook: simulate a confirmed fall so the voice wake task runs
      // the confirmation flow (prompt -> listen for 安全/确认 -> report/cancel).
      fall_detector_trigger_pending();
      break;
    case 'g':
      // Query the CT511N module's GPS fix (the module runs positioning only).
      ct511n_send_at("AT+MGPSC=1", 3000);
      ct511n_send_at("AT+GPSST", 3000);
      ct511n_send_at("AT+MGPSGET=ALL,0", 2000);
      break;
    case 'W':
      // Enter SoftAP provisioning: helmet opens "JuhangHelmet" hotspot with a
      // config page at 192.168.4.1 (use the companion app or a browser).
      networkStartSoftApProvisioning();
      break;
  }
}
}  // namespace

void setup() {
  Serial.begin(115200);
  esp_log_level_set("*", ESP_LOG_INFO);  // Surface ESP_LOG* from ported voice modules.
  delay(800);
  Serial.println("Juhang rescue helmet: voice stage ready.");
  Serial.println("Serial: s=SOS, h=head abnormal, o=warning, n=clear alert, y=warning on, x=warning off, l=strip self-test, 1=lamp on, 0=lamp off, a=lamp auto, p=speaker test, m=mic level, c=cloud check, q=text, v=text voice, t=record voice turn, w=voice status, u=status speak, b=broadcast toggle, d=discovery report, f=fall confirm test.");

  initAudioOutput();
  initEdgeMedia();
  initSosButton();
  initHeadlamp();
  initSignalStrip();
  initLightSensor();
  initMpu6050();
  fall_detector_init();  // owns the MPU6050 bus on a 50 Hz task
  initMicrophone();
  initNetwork();
  initMqttClient();  // Wi-Fi: SOS, commands, sensor data, dispatch and voice.
  ct511n_init();     // Serial2 AT handshake + starts the GNSS engine
  if (CT511N_4G_GNSS_UPLINK_ENABLED && !ct511n_start_task()) {
    Serial.println("[4G] GNSS uplink task failed to start; Wi-Fi GNSS fallback remains available.");
  }
  tft_display_init();  // ST7789 test screen (GPIO38/39 are now the TFT SPI bus)
  applyEvent(RescueEvent::Normal);

  initVoiceSystem();
  initDeviceReporting();
}

void loop() {
  // AT 透传调试（临时）：USB 串口输入 AT 开头的命令 → 转发给 CT511N，回复打出来。
  // 测模块用，不影响其他以非 A 开头的串口命令（如 W 配网）。
  if (Serial.available() && Serial.peek() == 'A') {
    String line = Serial.readStringUntil('\n');
    line.trim();
    if (line.startsWith("AT")) {
      Serial2.print(line);
      Serial2.print("\r\n");
      delay(600);
      while (Serial2.available()) Serial.print((char)Serial2.read());
      Serial.println();
    }
  }
  // The ct511n background task owns the CT511N UART (connect/GPS/telemetry).
  // Publish a confirmed fall on the main loop: PubSubClient is not
  // thread-safe and the confirmation flow runs on the voice wake task.
  if (voice_controller_consume_fall_report()) {
    publishMqttSos("fall");
  }
  handleSerialSimulation();
  if (readSosTriggered()) applyEvent(RescueEvent::Sos);
  // Device-side cancel: after the triggering press has been released, holding
  // the button again for 2 s clears the emergency.  Without this arming step,
  // the original 3 s trigger press also satisfies the 2 s cancel threshold
  // and SOS cancels itself in the same loop.
  static bool sosCancelReported = false;
  static bool sosCancelArmed = false;
  static bool sosWasActive = false;
  const unsigned long sosHeld = sosButtonHeldMs();
  const bool sosActiveNow = currentEvent == RescueEvent::Sos;
  if (sosActiveNow && !sosWasActive) sosCancelArmed = false;
  if (currentEvent == RescueEvent::Sos) {
    if (sosHeld == 0) sosCancelArmed = true;
    if (sosCancelArmed && sosHeld >= SOS_CANCEL_MS && !sosCancelReported) {
      sosCancelReported = true;
      applyEvent(RescueEvent::Normal);
      play_broadcast_saved_cue();  // bright success cue
      if (!speakLocal("SOS求救已取消")) queueGuidance("SOS求救已取消");
      publishSosResolve();
    }
  }
  if (sosHeld == 0) sosCancelReported = false;
  if (currentEvent != RescueEvent::Sos) sosCancelArmed = false;
  sosWasActive = currentEvent == RescueEvent::Sos;
  updateLightSensor();
  updateHeadlamp(isDarkEnvironment());
  updateMicrophone();
  updateEdgeMedia();
  updateNetwork();
  // Touch must be handled before any optional network/cloud work.  In
  // particular, a just-connected phone hotspot may make an MQTT TCP attempt
  // fail slowly; page changes should never wait for that background work.
  tft_display_update(oledStatusText());
  updateMqttClient();
  // Presence, device telemetry and position are separate. Always report the
  // actual Wi-Fi device state; do not suppress it because 4G GNSS is enabled.
  if (millis() - lastTelemetryMs >= kTelemetryIntervalMs) {
    lastTelemetryMs = millis();
    publishTelemetry();
  }
  handlePendingSpeech();
  updateSignalStrip();
}
