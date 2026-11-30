#include "lvgl.h"
#include <TFT_eSPI.h>
#include <ui.h>
#include "screen2_ui.h"
#include "screen6_wifi.h"
#include <Wire.h>
#include <Adafruit_FT6206.h>
#include <WiFi.h>
#include <esp_system.h>   // esp_reset_reason()：每次启动打印上次复位原因，定位“周期重启”根因
#include <esp_heap_caps.h> // heap_caps_get_free_size / get_largest_free_block：周期堆监控
#include <freertos/FreeRTOS.h>  // 2026-10-15c：TaskStatus_t / uxTaskGetSystemState（任务栈水位取证）
#include <freertos/task.h>
#include "wifi_ntp.h"
#include <time.h>
#include "tempwet.h"
#include "heart_spo2.h"
#include "qmc_compass.h"
#include "things_cloud.h"
#include "AudioManager.h"
#include "ws2812.h"
#include "VoiceRecognizer.h"
#include "brightness.h"
#include "power_mgr.h"      // 低功耗：自动息屏/调暗 + CPU 动态调频（不做 light/deep sleep）
#include "hr_chart.h"
#include "ai_chat.h"        // DeepSeek 智能聊天模块
#include "gps.h"            // GPS 经纬度模块（label59/60 显示）
#include "navigation.h"     // 救援地点下发 / 导航 HUD（网页 → ESP32 导航）
#include "map_view.h"       // 地图屏：高德静态图 + 矢量路线 + 触摸缩放/平移 + 自身/目标点
#include "rescue_mqtt.h"    // 救援后端 MQTT（花生壳隧道，接收导航指令 + 在线心跳）
#include "cellular.h"       // 4G 冗余通道（DX-CT511N，WiFi 不可达时启用）
#include "mem_diag.h"       // 2026-10-15c：任务栈水位取证登记（纯诊断）
#include "battery.h"        // INA219 外接电池剩余电量监测（挂触摸屏 I2C 总线 18/16）
#include <string.h>   // strstr（按天气文字匹配图标）

// 天气数据互斥锁（在 wifi_ntp.cpp 中创建），保护 loop 读 / net_task 写
extern SemaphoreHandle_t weatherMutex;

static const uint16_t screenWidth  = 320;
static const uint16_t screenHeight = 240;
static lv_disp_draw_buf_t draw_buf;
// ★ 2026-10-16 内存修复：原为 static lv_color_t buf[320*240/10] ⇒ 15,360 字节【常驻内部 DRAM】的 .bss，
//   经 ELF 取证确认（firmware.map: .bss._ZL3buf 0x3c00 @ main.cpp.o），是内部堆长期不足 70KB 的主要来源之一。
//   改为动态分配并【优先落 PSRAM】：flush 走阻塞式 tft.pushColors（无 DMA，CPU 逐像素读），
//   从 PSRAM 读不成瓶颈（SPI 40MHz ~5MB/s 才是瓶颈），故可安全把这 15KB 从内部 DRAM 挪走。
static lv_color_t *buf = nullptr;
TFT_eSPI tft = TFT_eSPI(screenWidth, screenHeight);
Adafruit_FT6206 ts = Adafruit_FT6206();

static uint32_t lastWeatherUpdate = 0;
static uint32_t lastUiRefreshTick = 0;
const uint32_t UI_REFRESH_INTERVAL = 400;
static uint32_t lastHrSampleTick = 0;   // 心率趋势图：每秒采样
static uint32_t lastHrMinuteTick = 0;   // 心率趋势图：每分钟结算
static uint32_t bootMs = millis();
static uint32_t lastHeapLogTick = 0;    // 周期堆监控：每 30s 打印 free/minfree/largest，定位缓慢泄漏

#if LV_USE_LOG != 0
void my_print(const char * buf) { Serial.printf(buf); Serial.flush(); }
#endif

void my_disp_flush( lv_disp_drv_t *disp, const lv_area_t *area, lv_color_t *color_p )
{
    uint32_t w = area->x2 - area->x1 + 1;
    uint32_t h = area->y2 - area->y1 + 1;
    tft.startWrite();
    tft.setAddrWindow(area->x1, area->y1, w, h);
    tft.pushColors((uint16_t *)&color_p->full, w * h);
    tft.endWrite();
    lv_disp_flush_ready(disp);
}

// 触摸双点全局（供地图屏做捏合/拖动手势）。结构体与 extern 声明见 map_view.h。
touch_pt_t g_touchPts[MAX_TOUCH_PTS];
uint8_t    g_touchCount = 0;

void my_touchpad_read( lv_indev_drv_t * indev_driver, lv_indev_data_t * data )
{
    uint8_t n = ts.touched();          // FT6206：返回当前触点数量（0/1/2）
    if (n > 0) power_mgr_touch();      // 低功耗：一有触摸就刷新活跃计时并立即唤醒屏幕
    g_touchCount = 0;
    for (uint8_t i = 0; i < MAX_TOUCH_PTS; i++) {
        if (i >= n) break;
        TS_Point p = ts.getPoint(i);   // 第 i 个触点
        int16_t tx = screenWidth - p.y; // 与现有单点映射保持一致（屏幕旋转）
        int16_t ty = p.x;
        if (tx < 0) tx = 0; if (tx >= (int16_t)screenWidth)  tx = screenWidth - 1;
        if (ty < 0) ty = 0; if (ty >= (int16_t)screenHeight) ty = screenHeight - 1;
        g_touchPts[g_touchCount].x = tx;
        g_touchPts[g_touchCount].y = ty;
        g_touchCount++;
    }
    // 向 LVGL 继续上报主触点（保持原有单指交互行为不变）
    if (n > 0) {
        data->state = LV_INDEV_STATE_PR;
        data->point.x = g_touchPts[0].x;
        data->point.y = g_touchPts[0].y;
    } else {
        data->state = LV_INDEV_STATE_REL;
    }
}

// 与 qmc_compass.cpp 同理：SquareLine 重导删掉了 ui.h 中这两个符号的声明，
// 但像素数据 .c 仍留在 lib/ui/src，这里重新声明以恢复天气图标映射。
extern const lv_img_dsc_t ui_img_63325850;  // 雷雨
extern const lv_img_dsc_t ui_img_snow_png;  // 雪

// 按心知天气“文字描述”映射图标（比数字 code 更稳：心知天气不同版本/文档的
// condition code 数字会漂移，但 text_day 的中文描述是稳定的）。
// 例：暴雨/小雨/大雨/阵雨/中雨/降雨 → 雨；雷阵雨 → 雷雨；雪/阵雪/暴雪/雨夹雪 → 雪；
//      晴 → 太阳；阴/多云/雾/霾/沙/风 → 云。
const void* getWeatherImgSrc(const char* text)
{
    if(!text || !*text) return &ui_img_cloudy_png;
    if(strstr(text, "雷"))               return &ui_img_63325850;   // 雷阵雨/强雷阵雨/雷阵雨伴冰雹 → 雷雨
    if(strstr(text, "雪") || strstr(text, "冰雹")) return &ui_img_snow_png;  // 雪类 / 冰雹 → 雪
    if(strstr(text, "雨"))               return &ui_img_rain_png;   // 暴雨/小雨/大雨/阵雨/中雨/雨夹雪/降雨 → 雨
    if(strstr(text, "晴"))               return &ui_img_sun_png;    // 晴/晴间多云 → 太阳
    return &ui_img_cloudy_png;                                          // 阴/云/雾/霾/沙/风/其它 → 云
}

// 单条天气渲染：气象写入 lab（如 label7/9/10），温度区间写入 tempLab（如 label63/64/65）
static void setWeatherLabel(lv_obj_t* lab, lv_obj_t* tempLab, lv_obj_t* img,
                            const char* text, const char* low, const char* high)
{
    if(!text || !*text || strcmp(text, "无数据") == 0)
    {
        lv_label_set_text(lab, "暂无");
        lv_label_set_text(tempLab, "--");
        lv_img_set_src(img, &ui_img_cloudy_png);
        return;
    }
    lv_label_set_text(lab, text);                 // 气象（第一行）
    char tbuf[32];
    snprintf(tbuf, sizeof(tbuf), "%s~%s℃", low, high);  // 温度区间
    lv_label_set_text(tempLab, tbuf);
    lv_img_set_src(img, getWeatherImgSrc(text));
}

// 渲染三日天气。★ 与 NTP 校时解耦：原先天气只在“已校时”分支里画，
// 一旦 NTP 失败就连带天气永远显示“暂无天气”（哪怕天气其实已经拉到了）。
// 现在两个分支都调用它，只要天气拉到就显示。
static void refreshWeatherUI()
{
    if (!(weatherMutex && xSemaphoreTake(weatherMutex, pdMS_TO_TICKS(50)) == pdTRUE)) return;
    setWeatherLabel(ui_Label7,  ui_Label63, ui_Image4, g_weatherData.todayText,    g_weatherData.todayLow,    g_weatherData.todayHigh);
    setWeatherLabel(ui_Label9,  ui_Label64, ui_Image5, g_weatherData.tomorrowText, g_weatherData.tomorrowLow, g_weatherData.tomorrowHigh);
    setWeatherLabel(ui_Label10, ui_Label65, ui_Image6, g_weatherData.afterText,    g_weatherData.afterLow,    g_weatherData.afterHigh);
    if(g_weatherData.city[0]) lv_label_set_text(ui_Label53, g_weatherData.city);

    // 风向（label39，仅风向）
    lv_label_set_text(ui_Label39, g_weatherData.windDir[0] ? g_weatherData.windDir : "--");
    // 风级（label66，仅风级）
    if (g_weatherData.windScale[0]) {
        char sbuf[16];
        snprintf(sbuf, sizeof(sbuf), "%s级", g_weatherData.windScale);
        lv_label_set_text(ui_Label66, sbuf);
    } else {
        lv_label_set_text(ui_Label66, "--");
    }
    // 注：空气质量显示已从 UI 移除（新 UI 不再有 label49）

    xSemaphoreGive(weatherMutex);
}

// 把剩余电量百分比刷到所有标注为“电量”的标签上（同一份数据同步到 7 个屏：
// 46=screen6、19=screen1、24=screen2、27=screen3、30=screen4、31=screen5、50=screen7）。
// 各 label 均做 NULL 判空，避免某个屏尚未创建/已销毁时报错。
static void refreshBatteryUI(void)
{
    char buf[16];
    if (g_batt_ok)
        snprintf(buf, sizeof(buf), "%d%%", g_batt_soc);
    else
        snprintf(buf, sizeof(buf), "--");   // INA219 未就绪（检查 SDA/SCL 是否并到 18/16、地址 0x40）
    if (ui_Label46) lv_label_set_text(ui_Label46, buf);
    if (ui_Label19) lv_label_set_text(ui_Label19, buf);
    if (ui_Label24) lv_label_set_text(ui_Label24, buf);
    if (ui_Label27) lv_label_set_text(ui_Label27, buf);
    if (ui_Label30) lv_label_set_text(ui_Label30, buf);
    if (ui_Label50) lv_label_set_text(ui_Label50, buf);
}

void refreshTimeUI()
{
    bool hasNtpSync = false;
    unsigned long timeStamp = get_epoch_time();
    // NTP有效时间戳：大于2025年对应时间
    if(timeStamp > 1740633600)
    {
        hasNtpSync = true;
    }

    // 未同步NTP：上电毫秒模拟时分，传感器正常显示
    if(!hasNtpSync)
    {
        uint32_t sec = (millis() - bootMs)/1000;
        uint16_t h = sec / 3600 % 24;
        uint16_t m = sec /60 % 60;
        char timeBuf[20];
        snprintf(timeBuf, sizeof(timeBuf), "%02d:%02d", h, m);
        lv_label_set_text(ui_Label41, "未联网校时");
        lv_label_set_text(ui_Label16, timeBuf);
        lv_label_set_text(ui_Label6, "");
        refreshWeatherUI();     // 未校时也照常显示天气（天气不依赖 NTP）
        dht_read_data();
        refresh_screen2_dht();
        qmc_read();
        refresh_compass_ui();
        refresh_screen3_spo2();
        return;
    }

    // NTP同步成功，渲染真实年月日星期+三日天气
    time_t rawTime = timeStamp;
    struct tm *timeInfo = localtime(&rawTime);
    int year  = timeInfo->tm_year + 1900;
    int month = timeInfo->tm_mon + 1;
    int day   = timeInfo->tm_mday;
    int hour  = timeInfo->tm_hour;
    int minute= timeInfo->tm_min;
    int week  = timeInfo->tm_wday;
    const char* weekStr[] = {"星期日","星期一","星期二","星期三","星期四","星期五","星期六"};

    char dateBuf[40];
    snprintf(dateBuf, sizeof(dateBuf), "%d年%d月%d日", year, month, day);
    lv_label_set_text(ui_Label41, dateBuf);

    char timeBuf[20];
    snprintf(timeBuf, sizeof(timeBuf), "%02d:%02d", hour, minute);
    lv_label_set_text(ui_Label16, timeBuf);
    lv_label_set_text(ui_Label6, weekStr[week]);
    refreshScreen2UI(rawTime);

    // 读取天气数据需加锁，避免与后台 net_task 的写入产生跨核竞争（锁在函数内部）
    refreshWeatherUI();

    dht_read_data();
    refresh_screen2_dht();
    qmc_read();
    refresh_compass_ui();
    refresh_screen3_spo2();   // ⚠️ 之前漏了：NTP 同步后血氧页面也需持续刷新，否则永远停在 --
}
// ★ 2026-10-14j 内存普查打点（诊断用：定位"谁把内部 DRAM 吃光了"）。
//   背景：实测串口里内部堆长期只剩 24~36KB（wb_cmd_diag2.txt），而百度 ASR 与救援遥测 HTTP
//   都有 70KB 的 TLS 门槛 ⇒ 两条链路全被拦，表现为"语音说完没反应 / 设备在网页不在线"。
//   heap   = 当前空闲 DRAM
//   largest= 最大【连续】空闲块 —— mbedTLS 握手真正吃的是连续块，比总量更关键
//   min    = 开机以来历史最低水位（若 min 与当前接近，说明一直这么紧，而非某个瞬时峰值）
static void heapTag(const char* tag) {
  Serial.printf("[堆] %s heap=%u largest=%u min=%u\n", tag,
                (unsigned)ESP.getFreeHeap(),
                (unsigned)ESP.getMaxAllocHeap(),
                (unsigned)ESP.getMinFreeHeap());
}

// ======================== 2026-10-15c：内存取证增强（纯诊断，不改任何功能逻辑） ========================
// 【为什么必须这么量，而不是凭感觉砍栈】
//   ① 任务栈是【常驻】占用：创建后永不归还，是内部 DRAM 最大的固定开销。本工程实测常驻合计 ~60KB：
//      ai_worker 16384 / audioTask 16384 / map_task 10240 / net_task 10240 / nav_task 8192
//      —— 比设备剩余的全部内部堆还多，是"内部 DRAM 长期只剩 24~36KB"的主要来源。
//   ② 但直接砍栈有【栈溢出】风险。正确依据是 usStackHighWaterMark：
//      remain = 该任务自启动以来的最低剩余栈。若声明 16384 却长期 remain=12000，
//      说明峰值只用了 ~4384，砍到 8192 仍有十足余量 —— 这就是"照着数字砍"。
//   ③ 堆侧除了总量，largest（最大连续块）才是 mbedTLS 握手真正的门槛；
//      min_ever 用来区分"长期这么紧"还是"某个瞬时峰值"。
// 用法：抓串口读 [MEM] / [MEMTASK] 两行，再据以调整各处 xTaskCreatePinnedToCore 的栈大小。
#define MEM_DIAG_HEAP_MS   30000UL   // 堆打点周期
#define MEM_DIAG_TASK_MS   60000UL   // 任务栈水位打点周期（高水位是累计最小值，慢一点无妨）

// ★ 采用方案（踩坑后定稿，2026-10-15c 编译实测）：
//   本 SDK 预编译库里【没有】 uxTaskGetSystemState() / vTaskList() 的符号 —— 头文件里有声明，
//   链接却报 undefined reference（用 nm 把所有 .a 扫一遍确认如此）；
//   但 uxTaskGetStackHighWaterMark() 是【可用】的 ⇒ 改为：各任务创建后把自己【句柄】登记进来，
//   这里拿句柄逐个查水位。declared 由创建处传入，保证与 xTaskCreatePinnedToCore 的第 3 参数同源不失配。
struct MemTaskReg { const char* name; TaskHandle_t handle; unsigned declared; };
static MemTaskReg g_memReg[16];
static unsigned   g_memRegN = 0;

void memDiagRegister(const char* name, TaskHandle_t handle, unsigned declaredStackBytes)
{
  if (g_memRegN >= sizeof(g_memReg) / sizeof(g_memReg[0])) return;   // 表满则丢弃，绝不影响正常功能
  g_memReg[g_memRegN].name     = name;
  g_memReg[g_memRegN].handle   = handle;
  g_memReg[g_memRegN].declared = declaredStackBytes;
  g_memRegN++;
}

static void memDiagTasks()
{
  // loopTask（Arduino 主循环，loop() 所在）句柄拿不到，用 NULL 查自己
  const unsigned selfWords = (unsigned)uxTaskGetStackHighWaterMark(NULL);
  Serial.printf("[MEMSELF] loopTask remain=%u bytes\n", selfWords * (unsigned)sizeof(StackType_t));

  Serial.println("[MEMTASK] remain=历史最低剩余栈(字节) declared=源码声明值 peak=据此反推的峰值已用");
  for (unsigned i = 0; i < g_memRegN; i++) {
    // ⚠️ 临时任务（如 asr_up）删除后句柄失效，再查水位是未定义行为 ⇒ 一律不登记临时任务，
    //    这里遇到 NULL 也直接跳过。
    if (g_memReg[i].handle == NULL) continue;
    const unsigned remain   = (unsigned)uxTaskGetStackHighWaterMark(g_memReg[i].handle) * (unsigned)sizeof(StackType_t);
    const unsigned declared = g_memReg[i].declared;
    const unsigned peak     = (declared > remain) ? (declared - remain) : 0u;
    Serial.printf("[MEMTASK] %-12s remain=%6u declared=%6u peak=%6u\n",
                  g_memReg[i].name, remain, declared, peak);
  }
}

static void memDiagHeap()
{
  const size_t iFree = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
  const size_t iMax  = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL);
  const size_t iMin  = heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL);
  const size_t pFree = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
  const size_t pMax  = heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM);
  Serial.printf("[MEM] internal free=%u largest=%u min_ever=%u | psram free=%u largest=%u | ASR门槛70000: %s\n",
                (unsigned)iFree, (unsigned)iMax, (unsigned)iMin,
                (unsigned)pFree, (unsigned)pMax,
                (iFree >= 70000u) ? "OK" : "不足 → ASR/遥测TLS被跳过");
}

static void memDiagTick()
{
  static unsigned long lastHeapMs = 0;
  static unsigned long lastTaskMs = 0;
  const unsigned long now = millis();
  if (now - lastHeapMs >= MEM_DIAG_HEAP_MS) { lastHeapMs = now; memDiagHeap(); }
  if (now - lastTaskMs >= MEM_DIAG_TASK_MS) { lastTaskMs = now; memDiagTasks(); }
}

void setup()
{
  // TX 缓冲默认仅 128 字节，一次写入超长行（如 GPS 模块回带的整帧 NMEA）会撑爆缓冲，
  // 多字节 UTF-8 汉字在包边界被截断就显示成乱码。加大到 2KB 可基本消除该现象。
  Serial.setTxBufferSize(2048);
  Serial.begin(115200);
  delay(100);
  heapTag("setup起点");   // ★ 内存普查：这是"裸机空闲堆"，后面各 init 逐个吃掉多少一目了然
  Serial.printf("[BOOT] 诊断 v20261015c: 内存取证 [MEM]每%lus / [MEMTASK]任务栈水位每%lus\n",
                (unsigned long)(MEM_DIAG_HEAP_MS / 1000UL), (unsigned long)(MEM_DIAG_TASK_MS / 1000UL));

  // 固件构建时间戳：排障时用来确认烧录的到底是不是刚编译的那一版。
  // 编译器在每次重编 main.cpp 时替换 __DATE__/__TIME__，对不上就说明烧的是旧固件。
  Serial.println();
  Serial.printf("[BOOT] 固件构建时间: %s %s\n", __DATE__, __TIME__);
  // 重启原因诊断：rst:0xc 等复位码无法区分“看门狗/软件重启/异常”，这里打印可读原因，
  // 配合串口在重启前一刻的 panic/backtrace，可定位“每隔一段时间自动重启”的根因。
  {
    esp_reset_reason_t r = esp_reset_reason();
    const char* why = "UNKNOWN";
    switch (r) {
      case ESP_RST_POWERON:   why = "POWERON(上电)"; break;
      case ESP_RST_SW:        why = "SW(软件esp_restart)"; break;
      case ESP_RST_PANIC:     why = "PANIC(异常/crash)"; break;
      case ESP_RST_INT_WDT:   why = "INT_WDT(core中断看门狗)"; break;
      case ESP_RST_TASK_WDT:  why = "TASK_WDT(任务看门狗超时)"; break;
      case ESP_RST_WDT:       why = "WDT(看门狗)"; break;
      case ESP_RST_DEEPSLEEP: why = "DEEPSLEEP(深度睡眠唤醒)"; break;
      case ESP_RST_BROWNOUT:  why = "BROWNOUT(电压跌落)"; break;
      case ESP_RST_SDIO:      why = "SDIO"; break;
      default:                break;
    }
    Serial.printf("[BOOT] 上次复位原因: %d (%s)\n", (int)r, why);
  }
  Serial.println("[BOOT] >>> 地图导航固件 v2 流式下载 <<<");
  // 救援后端连接参数：烧录后用串口首屏确认下面地址是否与你改的花生壳映射一致，
  // 不一致即说明烧进设备的是旧固件（旧版 RESCUE_API_BASE_HTTP 仍是 :10080，会导致永远 0 在线）。
  Serial.printf("[BOOT] RESCUE_API_BASE      = %s\n", RESCUE_API_BASE);
  Serial.printf("[BOOT] RESCUE_API_BASE_HTTP = %s\n", RESCUE_API_BASE_HTTP);
  Serial.printf("[BOOT] RESCUE_DEVICE_ID     = %s\n", RESCUE_DEVICE_ID);
  Serial.flush();

  // ========== 优先初始化屏幕LVGL（最关键！不被LED阻塞）==========
  lv_init();
  tft.begin();
  tft.setRotation(3);
  brightness_init();          // 初始化背光 PWM（替代原 analogWrite(4,255)），并应用上次保存亮度
  power_mgr_init();           // 低功耗：启动"自动调暗→息屏"与 CPU 动态调频
  delay(100);
  Wire.begin(18, 16);
  pinMode(17, OUTPUT);
  digitalWrite(17, LOW);
  delay(50);
  digitalWrite(17, HIGH);
  delay(80);
  ts.begin(40);

  // LV缓冲区、显示、触摸全部注册
  // ★ 2026-10-16：绘制缓冲优先分配在 PSRAM（原先静态 15KB 占内部 DRAM）。分配失败才退回内部 RAM。
  if (buf == nullptr) {
    const size_t lvBufBytes = (size_t)screenWidth * screenHeight / 10 * sizeof(lv_color_t);
    buf = (lv_color_t *)heap_caps_malloc(lvBufBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (buf == nullptr) {
      buf = (lv_color_t *)heap_caps_malloc(lvBufBytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
      Serial.printf("[LVGL] 绘制缓冲 %uB → 内部RAM(PSRAM分配失败,兜底)\n", (unsigned)lvBufBytes);
    } else {
      Serial.printf("[LVGL] 绘制缓冲 %uB → PSRAM(内部DRAM省下%uB)\n", (unsigned)lvBufBytes, (unsigned)lvBufBytes);
    }
  }
  lv_disp_draw_buf_init(&draw_buf, buf, nullptr, screenWidth * screenHeight / 10);
  static lv_disp_drv_t disp_drv;
  lv_disp_drv_init(&disp_drv);
  disp_drv.hor_res = screenWidth;
  disp_drv.ver_res = screenHeight;
  disp_drv.flush_cb = my_disp_flush;
  disp_drv.draw_buf = &draw_buf;
  lv_disp_drv_register(&disp_drv);
  static lv_indev_drv_t indev_drv;
  lv_indev_drv_init(&indev_drv);
  indev_drv.type = LV_INDEV_TYPE_POINTER;
  indev_drv.read_cb = my_touchpad_read;
  lv_indev_drv_register(&indev_drv);
  ui_init();
  lv_timer_handler();   // 立即绘制首帧，避免开机黑屏（GPS 初始化已移后台，setup 不再长时间阻塞）
  delay(100);

  // ========== 抗 SquareLine 重导：在 ui_init() 之后统一挂事件 ==========
  screen6_wifi_init();     // screen6 亮度滑块 + WiFi 连接 UI
  screen2_ensure_clicks(); // 给“设置”齿轮图补 CLICKABLE，否则点了无反应
  ai_chat_init();          // DeepSeek 智能聊天：创建后台请求任务
  ai_chat_screen7_init();  // 给 screen7 的 switch2 挂“关闭即清空聊天”
  hr_chart_attach();       // 给 screen3 挂“进入页面重初始化心率图”（抗 SquareLine 重导丢失回调）
  map_view_init();         // 地图屏：建屏 + 在导航屏(ui_Screen5)加“查看地图”入口
  heapTag("UI+地图初始化后");

  // ========== 屏幕渲染完成后，再初始化LED、传感器 ==========
  led_init();
  // 上电默认关灯，由屏幕 Switch1 或语音指令控制

  wifi_ntp_init();
  heapTag("wifi_ntp后(WiFi栈+net_task)");
  dht_init();
  qmc_init();
  spo2_init();
  battery_init();          // INA219 电池监测：配置芯片（Wire 已在上方 begin(18,16)）
  cloudClient.enableDebuggingMessages();
  setupAudio();
  heapTag("setupAudio后(audioTask+I2S)");
  voice_recognizer_init();
  heapTag("语音初始化后(I2S1+预滚缓冲)");

  gps_start();             // GPS：放到 core0 后台任务异步初始化（内含约5s阻塞延时），setup 立即返回、屏幕秒亮
  navigation_start();      // 救援地点下发：启动后台轮询任务，网页下发目的地后自动开始导航
  rescue_mqtt_init();      // 救援后端 MQTT：配置 broker/主题（连接在主循环按需建立）
  heapTag("导航+MQTT初始化后");   // ★ 与下一行分开，避免 4G 的开销混进导航栈里
  cellular_init();         // 4G/GPS 模块：开机自动上电+建连（与 GPS 共用供电，已去掉手动开关）
  heapTag("setup结束(含4G上电)");

  // ⚠️ 关闭 core 0 的任务看门狗（Task WDT）。
  // 根因：net_task 跑在 core 0，里面要依次做【天气/逆地理 HTTPS + 救援 MQTT/HTTP 遥测】等阻塞式
  // 网络 I/O；其中 WiFiClientSecure 的 mbedTLS 握手是纯 CPU 计算、库内不 yield，握手稍慢（>5s）
  // 就会把 core 0 的 IDLE 任务饿死 → 触发 Task watchdog → 黑屏复位（串口可见
  // "Task watchdog got triggered ... CPU 0: net_task / Aborting"）。
  // 这类后台网络阻塞是合理行为，不该被看门狗杀掉；故关闭 core 0 的看门狗。
  // 注意：core 1（LVGL 主循环 loopTask）的看门狗仍保留，UI 真卡死时设备依旧会复位兜底。
  disableCore0WDT();
}

void loop()
{
  bool playing = audio_is_playing();
  lv_timer_handler(); // 必须第一行，优先刷新屏幕
  delay(playing ? 1 : 2);

  // 低功耗：语音播报期间视为"用户活跃"，避免正在播报时屏幕被判定闲置而息屏。
  // 注意仍然不会进入 light/deep sleep —— 那会停掉 WiFi 与麦克风，废掉语音唤醒和遥测。
  if (playing) power_mgr_touch();
  power_mgr_tick();   // 按闲置时长自动调暗/息屏，并切换 CPU 频率
  memDiagTick();      // ★2026-10-15c 内存取证：定期打 [MEM] 堆 / [MEMTASK] 任务栈水位（纯诊断）

  // 网络（WiFi/NTP/天气/MQTT）已迁移到独立 FreeRTOS 后台任务 net_task，
  // 这里不再调用任何网络阻塞函数，开机即可立即刷新直连传感器。
  // 音频播放也已迁移到独立高优先级任务（AudioManager.cpp 的 audio_task）。

  // 语音识别状态机（非阻塞；播报中内部已跳过录音）
  voice_recognizer_task();

  // 心率/血氧：每轮持续排 FIFO、按 100Hz 累积，窗口满后计算（5s 一次，开销低）
  spo_read_raw();

  // GPS：把串口 NMEA 喂给 TinyGPSPlus（非阻塞），并节流刷新 screen5 的经纬度标签
  gps_update();
  // 导航 HUD：有网页下发的救援地点时，实时刷新距离/方位/地图
  navigation_refresh_ui();
  // 地图屏：处理触摸手势（缩放/平移）、刷新自身/目标点/矢量路线、按需拉取高德静态图
  map_view_refresh();
  // 救援后端 MQTT 与 HTTP 遥测已迁入 net_task（core0 后台任务），不再占用主循环，
  // 避免 connect()/http.POST() 同步阻塞导致屏幕卡死（见 rescue_mqtt.cpp / wifi_ntp.cpp）。
  // 电池监测：INA219 采样（内部已节流，约 1s 一次），刷新全局电压/电流/剩余%
  battery_update();
  if (millis() - lastUiRefreshTick > UI_REFRESH_INTERVAL) {
      screen5_update_gps();   // 仅当 screen5 已加载才更新 label59/60（内部已判空）
      refreshBatteryUI();     // 把剩余电量百分比刷到 7 个“电量”标签（内部已判空）
  }

  led_breath(0, 255, 0);

  if(millis() - lastUiRefreshTick > UI_REFRESH_INTERVAL)
  {
      lastUiRefreshTick = millis();   // ★ 原来漏了这句，导致 refreshTimeUI() 每轮 loop 都跑
                                      //   （DHT/QMC 的 I2C 读被每 2ms 打一次，白白吃满 CPU）
      refreshTimeUI();
    }

  // screen6 WiFi UI：扫描轮询 / 连接状态机 / 连接状态标签
  screen6_wifi_task();

  // 智能聊天：把后台 DeepSeek 回答刷到 screen7 的 textarea2
  ai_chat_poll();

  // 心率趋势图：每秒累加当前心率用于本分钟平均，每分钟结算并推入历史
  if(millis() - lastHrSampleTick > 1000) {
      lastHrSampleTick = millis();
      hr_chart_sample();
  }
  if(millis() - lastHrMinuteTick > 60000) {
      lastHrMinuteTick = millis();
      hr_chart_minute_tick();
  }

  // 周期堆监控：每 30s 打印 DRAM 余量/历史最低/最大连续块，便于从串口日志发现缓慢泄漏
  // （泄漏会在重启前表现为 free 单调下降、largest 块缩小、最终 esp-sha Failed to allocate → PANIC）。
  if (millis() - lastHeapLogTick > 30000) {
      lastHeapLogTick = millis();
      Serial.printf("[堆监控] free=%u minfree=%u internal=%u largest=%u\n",
                    (unsigned)ESP.getFreeHeap(),
                    (unsigned)ESP.getMinFreeHeap(),
                    (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                    (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
  }
}