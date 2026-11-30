#include <Arduino.h>
#include <esp_camera.h>
#include <ArduinoJson.h>
#include <PubSubClient.h>
#include <WiFi.h>
#include <time.h>
#include <math.h>
#include <esp_http_server.h>
#include <freertos/semphr.h>

// ---- tflite-micro 推理 ----
#include "tensorflow/lite/micro/all_ops_resolver.h"
#include "tensorflow/lite/micro/micro_interpreter.h"
#include "tensorflow/lite/schema/schema_generated.h"
#include "model_int8_data.h"  // model_tflite[] / model_tflite_len（自动生成）

#include "camera_pins.h"
#include "camera_secrets.h"
#include "camera_cloud.h"

namespace {

constexpr char CAMERA_ID[] = "camera_01";
constexpr char HELMET_ID[] = "helmet_01";
constexpr char CAMERA_COMMAND_TOPIC[] = "rescue/camera/camera_01/command";
constexpr char CAMERA_ACK_TOPIC[] = "rescue/camera/camera_01/ack";
constexpr char CAMERA_STATUS_TOPIC[] = "rescue/camera/camera_01/status";
constexpr char CAMERA_EVENT_TOPIC[] = "rescue/camera/camera_01/event";
constexpr uint32_t WIFI_RETRY_MS = 5000;
constexpr uint32_t MQTT_RETRY_MS = 4000;
constexpr uint32_t PRESENCE_HEARTBEAT_MS = 30000;

// ---- 检测参数（轻量 + 实用：低频扫描、稳定确认、冷却防连拍） ----
constexpr uint32_t INFER_INTERVAL_MS = 3000;    // 每 3 秒扫一次
constexpr uint32_t CAPTURE_COOLDOWN_MS = 60000; // 触发后 60 秒冷却
constexpr float CONFIDENCE_THRESHOLD = 0.70f;   // 置信度阈值（可调）
constexpr int STABLE_CONSECUTIVE = 2;           // 连续 2 次同目标才触发
constexpr int MODEL_INPUT = 96;                  // 模型输入 96x96

const char* DETECT_LABELS[] = {"person", "cat", "dog", "background"};

// ---- 推理资源 ----
// 300KB arena 放内部 SRAM 会 DRAM 溢出，改放 PSRAM（启动时分配一次、16 字节对齐）。
constexpr int kArenaSize = 300 * 1024;
static uint8_t* tensor_arena = nullptr;
static tflite::MicroInterpreter* interpreter = nullptr;
static TfLiteTensor* input_tensor = nullptr;
static TfLiteTensor* output_tensor = nullptr;

WiFiClient mqttTransport;
PubSubClient mqttClient(mqttTransport);
uint32_t lastWifiAttemptAt = 0;
uint32_t lastMqttAttemptAt = 0;
uint32_t lastPresenceHeartbeatAt = 0;

uint32_t lastInferAt = 0;
uint32_t lastCaptureAt = 0;
int consecutiveDetections = 0;
int lastDetectedClass = -1;
SemaphoreHandle_t cameraLock = nullptr;
httpd_handle_t streamServer = nullptr;
bool streamAddressLogged = false;
bool handleCapture(const String& requestId, const String& eventId);

// ---- 任务目标（跟随后台任务管理：只触发目标类别，避免非目标也拍照上传） ----
constexpr uint32_t MISSION_REFRESH_MS = 30000;
uint32_t lastMissionRefreshAt = 0;
bool missionTargetsLoaded = false;
bool allowedClass[3] = {true, true, true};  // 默认全识别（person/cat/dog）

String decodeChunkedBody(const String& raw);

void fetchMissionTargets() {
  String body;
  int status = -1;
  if (!cameraCloudRequest("GET", "/api/mission-context", "", "", nullptr, 0, "", status, body, 10000) || status != 200) {
    Serial.printf("[AI] 任务拉取失败 HTTP=%d，保留上次任务目标\n", status);
    return;
  }
  JsonDocument doc;
  if (deserializeJson(doc, body)) {
    Serial.println("[AI] 任务拉取失败：JSON 解析错误");
    return;
  }
  JsonArray targets = doc["detectTargets"].as<JsonArray>();
  missionTargetsLoaded = true;
  if (targets.isNull()) {
    // 任务未设目标 → 默认全识别
    allowedClass[0] = allowedClass[1] = allowedClass[2] = true;
  } else {
    allowedClass[0] = allowedClass[1] = allowedClass[2] = false;
    for (JsonVariant v : targets) {
      const char* t = v.as<const char*>();
      if (t == nullptr) continue;
      if (strcmp(t, "person") == 0) allowedClass[0] = true;
      else if (strcmp(t, "cat") == 0) allowedClass[1] = true;
      else if (strcmp(t, "dog") == 0) allowedClass[2] = true;
    }
  }
  Serial.printf("[AI] 任务目标已同步: person=%d cat=%d dog=%d\n",
                allowedClass[0], allowedClass[1], allowedClass[2]);
}

bool classAllowed(int cls) {
  if (!missionTargetsLoaded) return true;  // 未拉到任务默认允许
  if (cls < 0 || cls > 2) return false;
  return allowedClass[cls];
}

// 解码 HTTP chunked（分块传输）响应体。花生壳隧道/后端常返回 Transfer-Encoding: chunked。
String decodeChunkedBody(const String& raw) {
  int headerEnd = raw.indexOf("\r\n\r\n");
  if (headerEnd < 0) headerEnd = raw.indexOf("\n\n");
  if (headerEnd < 0) return "";
  String body;
  int pos = headerEnd + (raw.indexOf("\r\n\r\n") >= 0 ? 4 : 2);
  while (pos < raw.length()) {
    int lineEnd = raw.indexOf("\r\n", pos);
    if (lineEnd < 0) lineEnd = raw.indexOf("\n", pos);
    if (lineEnd < 0) break;
    String sizeHex = raw.substring(pos, lineEnd);
    sizeHex.trim();
    const long chunkSize = strtol(sizeHex.c_str(), nullptr, 16);
    pos = lineEnd + 2;
    if (chunkSize <= 0) break;
    body += raw.substring(pos, pos + chunkSize);
    pos += chunkSize + 2;  // 跳过块尾 CRLF
  }
  return body;
}

bool initializeCamera() {
  camera_config_t config{};
  config.ledc_channel = LEDC_CHANNEL_0;
  config.ledc_timer = LEDC_TIMER_0;
  config.pin_d0 = CAM_PIN_Y2;
  config.pin_d1 = CAM_PIN_Y3;
  config.pin_d2 = CAM_PIN_Y4;
  config.pin_d3 = CAM_PIN_Y5;
  config.pin_d4 = CAM_PIN_Y6;
  config.pin_d5 = CAM_PIN_Y7;
  config.pin_d6 = CAM_PIN_Y8;
  config.pin_d7 = CAM_PIN_Y9;
  config.pin_xclk = CAM_PIN_XCLK;
  config.pin_pclk = CAM_PIN_PCLK;
  config.pin_vsync = CAM_PIN_VSYNC;
  config.pin_href = CAM_PIN_HREF;
  config.pin_sccb_sda = CAM_PIN_SIOD;
  config.pin_sccb_scl = CAM_PIN_SIOC;
  config.pin_pwdn = CAM_PIN_PWDN;
  config.pin_reset = CAM_PIN_RESET;
  config.xclk_freq_hz = 20000000;
  config.pixel_format = PIXFORMAT_JPEG;

  if (psramFound()) {
    config.frame_size = FRAMESIZE_VGA;
    config.jpeg_quality = 12;
    config.fb_count = 2;
    config.fb_location = CAMERA_FB_IN_PSRAM;
    config.grab_mode = CAMERA_GRAB_LATEST;
  } else {
    config.frame_size = FRAMESIZE_QVGA;
    config.jpeg_quality = 16;
    config.fb_count = 1;
    config.fb_location = CAMERA_FB_IN_DRAM;
  }

  const esp_err_t result = esp_camera_init(&config);
  if (result != ESP_OK) {
    Serial.printf("[CAMERA] 初始化失败，错误码: 0x%X\n", result);
    return false;
  }

  sensor_t* sensor = esp_camera_sensor_get();
  Serial.printf("[CAMERA] 初始化成功，Sensor PID: 0x%04X，PSRAM: %s\n",
                sensor == nullptr ? 0 : sensor->id.PID,
                psramFound() ? "已探测" : "未探测");
  cameraLock = xSemaphoreCreateMutex();
  if (cameraLock == nullptr) {
    Serial.println("[CAMERA] 帧互斥锁创建失败");
    return false;
  }
  return true;
}

camera_fb_t* acquireFrame(uint32_t timeoutMs = 250) {
  if (cameraLock == nullptr || xSemaphoreTake(cameraLock, pdMS_TO_TICKS(timeoutMs)) != pdTRUE) return nullptr;
  camera_fb_t* frame = esp_camera_fb_get();
  if (frame == nullptr) xSemaphoreGive(cameraLock);
  return frame;
}

void releaseFrame(camera_fb_t* frame) {
  if (frame != nullptr) esp_camera_fb_return(frame);
  if (cameraLock != nullptr) xSemaphoreGive(cameraLock);
}

esp_err_t streamHandler(httpd_req_t* request) {
  static constexpr char kContentType[] = "multipart/x-mixed-replace;boundary=frame";
  httpd_resp_set_type(request, kContentType);
  httpd_resp_set_hdr(request, "Access-Control-Allow-Origin", "*");
  httpd_resp_set_hdr(request, "Cache-Control", "no-store, no-cache, must-revalidate");
  while (true) {
    camera_fb_t* frame = acquireFrame(500);
    if (frame == nullptr) continue;
    const char* header = "\r\n--frame\r\nContent-Type: image/jpeg\r\nContent-Length: ";
    char length[20];
    snprintf(length, sizeof(length), "%u\r\n\r\n", static_cast<unsigned>(frame->len));
    esp_err_t result = httpd_resp_send_chunk(request, header, strlen(header));
    if (result == ESP_OK) result = httpd_resp_send_chunk(request, length, strlen(length));
    if (result == ESP_OK) result = httpd_resp_send_chunk(request, reinterpret_cast<const char*>(frame->buf), frame->len);
    releaseFrame(frame);
    if (result != ESP_OK) break;  // Browser closed the live view.
  }
  return ESP_OK;
}

// The local command page uses this endpoint when an MQTT broker is not
// present.  The camera itself still uploads the resulting JPEG to Spring Boot,
// so snapshots, history and task status remain part of the normal platform.
esp_err_t captureHandler(httpd_req_t* request) {
  char query[192] = {};
  char requestId[96] = {};
  char eventId[96] = {};
  httpd_resp_set_hdr(request, "Access-Control-Allow-Origin", "*");
  if (httpd_req_get_url_query_len(request) >= sizeof(query)) {
    httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "query too long");
    return ESP_FAIL;
  }
  if (httpd_req_get_url_query_len(request) > 0) {
    httpd_req_get_url_query_str(request, query, sizeof(query));
    httpd_query_key_value(query, "requestId", requestId, sizeof(requestId));
    httpd_query_key_value(query, "eventId", eventId, sizeof(eventId));
  }
  if (requestId[0] == '\0') {
    httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "requestId required");
    return ESP_FAIL;
  }
  const bool uploaded = handleCapture(String(requestId), String(eventId));
  if (!uploaded) {
    httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR, "snapshot upload failed");
    return ESP_FAIL;
  }
  httpd_resp_send(request, nullptr, 0);
  return ESP_OK;
}

void startStreamServer() {
  httpd_config_t config = HTTPD_DEFAULT_CONFIG();
  config.server_port = 81;
  config.ctrl_port = 32800;
  config.stack_size = 6144;
  config.max_uri_handlers = 4;
  if (httpd_start(&streamServer, &config) != ESP_OK) {
    Serial.println("[STREAM] HTTP 服务启动失败");
    return;
  }
  httpd_uri_t streamUri{};
  streamUri.uri = "/stream";
  streamUri.method = HTTP_GET;
  streamUri.handler = streamHandler;
  if (httpd_register_uri_handler(streamServer, &streamUri) != ESP_OK) {
    httpd_stop(streamServer);
    streamServer = nullptr;
    Serial.println("[STREAM] /stream 路由注册失败");
    return;
  }
  httpd_uri_t captureUri{};
  captureUri.uri = "/capture";
  captureUri.method = HTTP_POST;
  captureUri.handler = captureHandler;
  if (httpd_register_uri_handler(streamServer, &captureUri) != ESP_OK) {
    httpd_stop(streamServer);
    streamServer = nullptr;
    Serial.println("[STREAM] /capture 路由注册失败");
    return;
  }
  Serial.println("[STREAM] HTTP 服务已就绪，等待热点连接后公布画面地址。");
}

bool setupInference() {
  tensor_arena = (uint8_t*)heap_caps_aligned_alloc(16, kArenaSize, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (tensor_arena == nullptr) {
    Serial.println("[AI] PSRAM arena 分配失败");
    return false;
  }
  const tflite::Model* model = tflite::GetModel(model_tflite);
  if (model->version() != TFLITE_SCHEMA_VERSION) {
    Serial.printf("[AI] 模型版本不匹配: %d\n", model->version());
    return false;
  }
  static tflite::AllOpsResolver resolver;
  static tflite::MicroInterpreter interp(model, resolver, tensor_arena, kArenaSize);
  interpreter = &interp;
  if (interpreter->AllocateTensors() != kTfLiteOk) {
    Serial.println("[AI] AllocateTensors 失败（arena 不够？）");
    return false;
  }
  input_tensor = interpreter->input(0);
  output_tensor = interpreter->output(0);
  Serial.printf("[AI] 推理就绪：输入 %dx%dx%d 类型=%d，模型 %u 字节\n",
                input_tensor->dims->data[1], input_tensor->dims->data[2],
                input_tensor->dims->data[3], input_tensor->type, model_tflite_len);
  return true;
}

// Squash 缩放 rgb888（与训练 image_dataset_from_directory 拉伸一致），纯整数近似双线性
void resizeRgb888(const uint8_t* src, int w0, int h0, uint8_t* dst, int w1, int h1) {
  for (int y = 0; y < h1; y++) {
    const int sy0 = (y * h0) / h1;
    const int sy1 = (sy0 + 1 < h0) ? sy0 + 1 : sy0;
    for (int x = 0; x < w1; x++) {
      const int sx0 = (x * w0) / w1;
      const int sx1 = (sx0 + 1 < w0) ? sx0 + 1 : sx0;
      for (int c = 0; c < 3; c++) {
        const int a = src[(sy0 * w0 + sx0) * 3 + c];
        const int b = src[(sy0 * w0 + sx1) * 3 + c];
        const int d = src[(sy1 * w0 + sx0) * 3 + c];
        const int e = src[(sy1 * w0 + sx1) * 3 + c];
        dst[(y * w1 + x) * 3 + c] = (uint8_t)((a + b + d + e + 2) >> 2);
      }
    }
  }
}

// 抓一帧 → 解码 → 缩到 96x96 → 推理 → 返回 (class, confidence)。帧在 PSRAM。
int runDetection(camera_fb_t* fb, float& confidence) {
  const int w0 = fb->width, h0 = fb->height;
  const size_t rgbBytes = (size_t)w0 * h0 * 3;
  uint8_t* rgb = (uint8_t*)heap_caps_malloc(rgbBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (rgb == nullptr) { Serial.println("[AI] PSRAM 解码缓冲分配失败"); return -1; }

  const bool ok = fmt2rgb888(fb->buf, fb->len, fb->format, rgb);
  if (!ok) { heap_caps_free(rgb); Serial.println("[AI] JPEG 解码失败"); return -1; }

  static uint8_t resized[MODEL_INPUT * MODEL_INPUT * 3];
  resizeRgb888(rgb, w0, h0, resized, MODEL_INPUT, MODEL_INPUT);
  heap_caps_free(rgb);

  // 填充输入：uint8 量化模型（scale≈1/127.5, zp=127），直接喂原始像素
  const size_t n = input_tensor->bytes;
  if (input_tensor->type == kTfLiteUInt8) {
    memcpy(input_tensor->data.uint8, resized, n);
  } else {  // kTfLiteInt8
    for (size_t i = 0; i < n; i++) input_tensor->data.int8[i] = (int8_t)(resized[i] - 128);
  }
  if (interpreter->Invoke() != kTfLiteOk) { Serial.println("[AI] Invoke 失败"); return -1; }

  int best = 0;
  float bestScore = -1e9f;
  const int outN = output_tensor->dims->data[output_tensor->dims->size - 1];
  for (int i = 0; i < outN; i++) {
    float v = (output_tensor->type == kTfLiteUInt8)
        ? (output_tensor->data.uint8[i] - output_tensor->params.zero_point) * output_tensor->params.scale
        : (output_tensor->data.int8[i] - output_tensor->params.zero_point) * output_tensor->params.scale;
    if (v > bestScore) { bestScore = v; best = i; }
  }
  confidence = bestScore;
  return best;
}

String nowIso8601() {
  const time_t now = time(nullptr);
  if (now < 1700000000) return "";
  struct tm local{};
  localtime_r(&now, &local);
  char buffer[32];
  strftime(buffer, sizeof(buffer), "%Y-%m-%dT%H:%M:%S+08:00", &local);
  return String(buffer);
}

void publishJson(const char* topic, JsonDocument& document, bool retained = false) {
  String payload;
  serializeJson(document, payload);
  mqttClient.publish(topic, payload.c_str(), retained);
}

void publishAck(const String& requestId, const char* status, const char* error = nullptr) {
  const String timestamp = nowIso8601();
  JsonDocument acknowledgement;
  acknowledgement["requestId"] = requestId;
  acknowledgement["command"] = "CAMERA_CAPTURE";
  acknowledgement["status"] = status;
  if (!timestamp.isEmpty()) acknowledgement["executedAt"] = timestamp;
  if (error != nullptr) acknowledgement["error"] = error;
  publishJson(CAMERA_ACK_TOPIC, acknowledgement);
}

bool uploadSnapshot(camera_fb_t* frame, const String& requestId, const String& eventId) {
  if (strlen(CAMERA_EDGE_DEVICE_TOKEN) == 0) {
    Serial.println("[CAMERA] 图片上传失败：请配置后台设备令牌");
    return false;
  }
  const String boundary = "----JuhangCameraBoundary";
  const String formPrefix = "--" + boundary + "\r\n"
      "Content-Disposition: form-data; name=\"requestId\"\r\n\r\n" + requestId + "\r\n"
      "--" + boundary + "\r\n"
      "Content-Disposition: form-data; name=\"eventId\"\r\n\r\n" + eventId + "\r\n"
      "--" + boundary + "\r\n"
      "Content-Disposition: form-data; name=\"image\"; filename=\"capture.jpg\"\r\n"
      "Content-Type: image/jpeg\r\n\r\n";
  const String formSuffix = "\r\n--" + boundary + "--\r\n";
  int status = -1;
  String response;
  const bool success = cameraCloudRequest("POST", String("/api/cameras/") + CAMERA_ID + "/snapshots",
      "multipart/form-data; boundary=" + boundary, formPrefix, frame->buf, frame->len, formSuffix,
      status, response, 20000) && status == 201;
  Serial.printf("[CAMERA] 图片上传：%s，%u 字节\n", success ? "成功" : "失败", static_cast<unsigned int>(frame->len));
  return success;
}

// 检测触发：抓拍 → 上传 → 发视觉事件（后端建"疑似受困"事件卡）
void triggerVisionEvent(camera_fb_t* frame, int cls, float confidence) {
  const String eventId = String("vis_") + String((uint32_t)(millis() / 1000)) + "_" + String(cls);
  const bool uploaded = uploadSnapshot(frame, "", eventId);
  if (!uploaded) { Serial.println("[AI] 快照上传失败，仍上报事件"); }

  JsonDocument event;
  event["deviceId"] = CAMERA_ID;
  event["helmetId"] = HELMET_ID;
  event["detectedClass"] = DETECT_LABELS[cls];
  event["confidence"] = confidence;
  event["eventId"] = eventId;
  event["timestamp"] = nowIso8601();
  publishJson(CAMERA_EVENT_TOPIC, event);
  Serial.printf("[AI] 已上报视觉事件：%s (%.2f)\n", DETECT_LABELS[cls], confidence);
}

// 每 3 秒一次的检测循环
void runDetectionLoop() {
  if (interpreter == nullptr) return;
  const uint32_t now = millis();
  if (now - lastInferAt < INFER_INTERVAL_MS) return;
  lastInferAt = now;

  camera_fb_t* frame = acquireFrame();
  if (frame == nullptr) return;

  float confidence = 0.0f;
  const int cls = runDetection(frame, confidence);
  releaseFrame(frame);
  if (cls < 0) return;

  Serial.printf("[AI] 识别：%s %.2f\n", DETECT_LABELS[cls], confidence);

  const bool isTarget = (cls == 0 || cls == 1 || cls == 2) && confidence >= CONFIDENCE_THRESHOLD && classAllowed(cls);
  if (!isTarget) {
    consecutiveDetections = 0;
    lastDetectedClass = -1;
    return;
  }

  if (cls == lastDetectedClass) consecutiveDetections++;
  else { consecutiveDetections = 1; lastDetectedClass = cls; }

  if (consecutiveDetections >= STABLE_CONSECUTIVE && now - lastCaptureAt >= CAPTURE_COOLDOWN_MS) {
    // 稳定确认 → 抓拍上传 + 事件
    camera_fb_t* shot = acquireFrame();
    if (shot != nullptr) {
      triggerVisionEvent(shot, cls, confidence);
      releaseFrame(shot);
    }
    lastCaptureAt = now;
    consecutiveDetections = 0;
  }
}

bool handleCapture(const String& requestId, const String& eventId) {
  camera_fb_t* frame = acquireFrame();
  if (frame == nullptr) {
    publishAck(requestId, "FAILED", "CAMERA_CAPTURE_FAILED");
    return false;
  }
  const bool uploaded = uploadSnapshot(frame, requestId, eventId);
  releaseFrame(frame);
  if (mqttClient.connected()) publishAck(requestId, uploaded ? "SUCCESS" : "FAILED", uploaded ? nullptr : "HTTP_UPLOAD_FAILED");
  return uploaded;
}

void onMqttMessage(char*, uint8_t* payload, unsigned int length) {
  JsonDocument command;
  if (deserializeJson(command, payload, length)) return;
  const String requestId = command["requestId"] | "";
  const String action = command["command"] | "";
  const String eventId = command["eventId"] | "";
  if (requestId.isEmpty() || action != "CAMERA_CAPTURE") return;
  Serial.printf("[CAMERA] 收到抓拍任务：%s\n", requestId.c_str());
  handleCapture(requestId, eventId);
}

void connectWifiIfNeeded() {
  if (WiFi.status() == WL_CONNECTED) {
    // esp_http_server 依赖已初始化的 Wi-Fi/LwIP。此前在 setup() 内过早
    // 启动会触发 xQueueSemaphoreTake 断言并重启。
    if (streamServer == nullptr) startStreamServer();
    if (streamServer != nullptr && !streamAddressLogged) {
      streamAddressLogged = true;
      Serial.printf("[STREAM] 实际局域网地址：http://%s:81/stream\n", WiFi.localIP().toString().c_str());
    }
    if (lastPresenceHeartbeatAt == 0 || millis() - lastPresenceHeartbeatAt >= PRESENCE_HEARTBEAT_MS) {
      lastPresenceHeartbeatAt = millis();
      int status = -1;
      String response;
      if (cameraCloudRequest("POST", String("/api/edge-media/devices/") + CAMERA_ID + "/heartbeat",
                             "", "", nullptr, 0, "", status, response, 8000) && status == 204)
        Serial.println("[PLATFORM] camera_01 已登记在线");
    }
    return;
  }
  streamAddressLogged = false;
  if (millis() - lastWifiAttemptAt < WIFI_RETRY_MS) return;
  lastWifiAttemptAt = millis();
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  Serial.println("[NETWORK] 正在连接热点…");
}

void connectMqttIfNeeded() {
  if (WiFi.status() != WL_CONNECTED || mqttClient.connected() || millis() - lastMqttAttemptAt < MQTT_RETRY_MS) return;
  lastMqttAttemptAt = millis();
  const char* will = "{\"status\":\"offline\"}";
  if (!mqttClient.connect(CAMERA_ID, CAMERA_MQTT_USERNAME, CAMERA_MQTT_PASSWORD, CAMERA_STATUS_TOPIC, 1, true, will)) {
    Serial.printf("[MQTT] 连接失败：%d\n", mqttClient.state());
    return;
  }
  mqttClient.subscribe(CAMERA_COMMAND_TOPIC, 1);
  JsonDocument online;
  online["status"] = "online";
  online["helmetId"] = HELMET_ID;
  publishJson(CAMERA_STATUS_TOPIC, online, true);
  Serial.println("[MQTT] camera_01 已上线");
}

}  // namespace

void setup() {
  Serial.begin(115200);
  delay(800);
  Serial.println();
  Serial.println("=== 炬航 camera_01 相机节点（AI 识别版）===");

  pinMode(CAM_PIN_FLASH_LED, OUTPUT);
  digitalWrite(CAM_PIN_FLASH_LED, LOW);

  if (!initializeCamera()) {
    Serial.println("[CAMERA] 请停止运行，核对排线、供电和相机型号后重新烧录。");
  }
  if (!setupInference()) {
    Serial.println("[AI] 推理初始化失败，仅保留抓拍功能。");
  }
  setenv("TZ", "CST-8", 1);
  tzset();
  configTime(8 * 3600, 0, "ntp.aliyun.com", "pool.ntp.org");
  Serial.println("[CAMERA] school-cloud-camera-20261020-r1: HTTPS verified, cloud MQTT, authenticated mission sync");
  mqttClient.setServer(CAMERA_MQTT_HOST, CAMERA_MQTT_PORT);
  mqttClient.setKeepAlive(60);
  mqttClient.setSocketTimeout(1);
  mqttClient.setCallback(onMqttMessage);
}

void loop() {
  connectWifiIfNeeded();
  connectMqttIfNeeded();
  mqttClient.loop();
  runDetectionLoop();
  // 目标未加载时 5 秒重试（WiFi/后端未就绪场景），加载后每 30 秒刷新
  const uint32_t missionInterval = missionTargetsLoaded ? MISSION_REFRESH_MS : 5000;
  if (millis() - lastMissionRefreshAt >= missionInterval) {
    lastMissionRefreshAt = millis();
    fetchMissionTargets();
  }
}
