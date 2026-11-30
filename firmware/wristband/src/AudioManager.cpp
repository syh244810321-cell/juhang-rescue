#include "AudioManager.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "mem_diag.h"       // 2026-10-15c：任务栈水位取证登记（纯诊断）
Audio audio;
#define I2S_DOUT 7
#define I2S_BCLK 8
#define I2S_LRC 3
// ===== 音频播放独立任务 =====
// 把 connecttohost + audio.loop() 从主循环剥离，单独以高优先级运行。
// 原因：音频库没有自带播放任务，i2s_write 直接发生在 audio.loop() 内部，
// 网络下载 + 解码 + I2S 输出全部挤在一次 audio.loop() 调用里。
// 主循环里 audio.loop() 被 LVGL 渲染 / 网络任务 / LED 呼吸夹在中间、调用不够密，
// 就会让 I2S DMA 缓冲被抽空 → 长句（天气/温湿度）一卡一顿，短句（开关灯）能扛过去。
// 独立任务持续高频泵 audio.loop()，彻底不受主循环争抢影响。
static TaskHandle_t   g_audioTask    = nullptr;
static SemaphoreHandle_t g_audioMux  = nullptr;
static String         g_pendingUrl;
static bool           g_hasUrl       = false;
static volatile bool  g_audioPlaying = false;
static void audio_task(void *arg);
void amp_enable(bool on)
{
#if AMP_EN_PIN >= 0
  pinMode(AMP_EN_PIN, OUTPUT);
  digitalWrite(AMP_EN_PIN, on ? AMP_EN_ACTIVE : (AMP_EN_ACTIVE == HIGH ? LOW : HIGH));
#endif
}
void setupAudio()
{
  audio.setPinout(I2S_BCLK, I2S_LRC, I2S_DOUT);
  audio.setVolume(21);
  amp_enable(true);   // 开机即开启功放（救援设备喇叭常开可接受；若 AMP_EN_PIN<0 则为空操作）
  g_audioMux = xSemaphoreCreateMutex();
  // 绑到 core 0（Arduino 主循环在 core 1），优先级高于主循环，保证音频优先
  // 栈按 [MEMTASK] 实测砍：声明 16384 时 remain=12880（峰值仅用 3504），
  // 砍到 8192 仍有 ~4.7KB 余量。省下的 8KB 内部 DRAM 直接抬高遥测/ASR 的 70KB 门槛可达性。
  xTaskCreatePinnedToCore(audio_task, "audioTask", 8192, NULL, 5, &g_audioTask, 0);
  memDiagRegister("audioTask", g_audioTask, 8192);   // 常驻任务，登记后主循环会打它的栈水位
}
void set_voice(const String &audioUrl)
{
  // 仅把 URL 交给音频任务，真正 connecttohost/loop 都在音频任务里执行
  if (g_audioMux) xSemaphoreTake(g_audioMux, portMAX_DELAY);
  g_pendingUrl = audioUrl;
  g_hasUrl = true;
  if (g_audioMux) xSemaphoreGive(g_audioMux);
}
bool audio_is_playing()
{
  return g_audioPlaying;
}
static void audio_task(void *arg)
{
  static bool runningPrev = false;
  for (;;) {
    // 1) 取待播放的 URL（若有）
    bool has = false;
    String url;
    if (g_audioMux) xSemaphoreTake(g_audioMux, portMAX_DELAY);
    if (g_hasUrl) { url = g_pendingUrl; g_hasUrl = false; has = true; }
    if (g_audioMux) xSemaphoreGive(g_audioMux);
    if (has) {
      Serial.printf("[AUDIO] 开始 connecttohost 下载+播放: %s\n", url.c_str());
      bool ok = audio.connecttohost(url.c_str());
      Serial.printf("[AUDIO] connecttohost 返回=%s\n", ok ? "OK" : "FAIL");
    }
    // 2) 高频泵音频（网络下载 + 解码 + I2S 输出都在这）
    audio.loop();
    // 3) 维护播放状态：避免 isRunning() 在初始化间隙返回 false 的“空洞”，
    //    仅在“已开始运行→停止”的下降沿才认为播放结束，防止后台网络任务钻空子抢带宽
    bool r = audio.isRunning();
    if (r && !runningPrev) {
      Serial.println(F("[AUDIO] 播放已开始(isRunning=true) -> 音频数据已送入 I2S"));
      g_audioPlaying = true;
    } else if (!r && runningPrev) {
      Serial.println(F("[AUDIO] 播放已结束(isRunning=false)"));
      g_audioPlaying = false;
    } else if (r) {
      g_audioPlaying = true;
    }
    runningPrev = r;
    vTaskDelay(1); // 让出 CPU，同时保证 audio.loop() 以高频率被调用
  }
}
