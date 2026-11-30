// Lightweight LVGL 8 configuration for the 320x240 rescue-helmet TFT.
// Unspecified options use LVGL's safe defaults from lv_conf_internal.h.
#ifndef LV_CONF_H
#define LV_CONF_H

#include <stddef.h>

#define LV_COLOR_DEPTH 16
#define LV_COLOR_16_SWAP 0
// LVGL 对象内存挪到 PSRAM：主固件内部 RAM 被语音模型/音频/WiFi 占满，
// 静态内存池会耗尽内部堆导致 WiFi PHY 建定时器失败（ESP_ERR_NO_MEM）崩溃重启。
// 这里改用 PSRAM 分配器（板子 8MB PSRAM 闲着），内部 RAM 立省一个池。
// LVGL 对象内存挪到 PSRAM，避免耗尽内部 RAM 导致 WiFi PHY 崩溃。
// 这里只声明函数，实现在 src/tft_display.cpp（那里能 include esp_heap_caps.h）。
#define LV_MEM_CUSTOM 1
#define LV_MEM_CUSTOM_ALLOC lv_mem_psram_alloc
#define LV_MEM_CUSTOM_FREE lv_mem_psram_free
#define LV_MEM_CUSTOM_REALLOC lv_mem_psram_realloc
void* lv_mem_psram_alloc(size_t size);
void lv_mem_psram_free(void* p);
void* lv_mem_psram_realloc(void* p, size_t size);
#define LV_MEM_SIZE (48U * 1024U)
#define LV_MEM_BUF_MAX_NUM 8
// 触摸采样提速到 10ms，快速点按不会被漏掉（默认 30ms）
#define LV_INDEV_DEF_READ_PERIOD 10
#define LV_USE_LOG 0
#define LV_USE_PERF_MONITOR 0
#define LV_USE_MEM_MONITOR 0
#define LV_USE_DEMO_WIDGETS 0
#define LV_USE_DEMO_KEYPAD_AND_ENCODER 0
#define LV_USE_DEMO_BENCHMARK 0
#define LV_USE_DEMO_STRESS 0
#define LV_USE_FS_STDIO 0
#define LV_USE_FS_POSIX 0
#define LV_USE_FS_WIN32 0
#define LV_USE_FS_FATFS 0
#define LV_USE_FS_LITTLEFS 0
#define LV_USE_CHART 1
#define LV_USE_CALENDAR 0
#define LV_USE_COLORWHEEL 0
#define LV_USE_ARC 1
#define LV_USE_BAR 1
#define LV_USE_BTN 1
#define LV_USE_BTNMATRIX 1
#define LV_USE_CANVAS 0
#define LV_USE_DROPDOWN 1
#define LV_USE_IMG 1
#define LV_USE_IMGBTN 1
#define LV_USE_LABEL 1
#define LV_USE_LINE 1
#define LV_USE_ROLLER 1
#define LV_USE_SLIDER 1
#define LV_USE_SWITCH 1
#define LV_USE_TEXTAREA 1
#define LV_USE_KEYBOARD 1
#define LV_USE_MENU 0
#define LV_USE_MSGBOX 0
#define LV_USE_TABLE 0
#define LV_USE_LIST 0
#define LV_USE_SPINBOX 1
#define LV_USE_TABVIEW 0
#define LV_USE_TILEVIEW 0
#define LV_USE_ANIMIMG 0
#define LV_USE_SPINNER 0
#define LV_USE_METER 0
#define LV_USE_LED 0
#define LV_USE_SPAN 0
#define LV_USE_WIN 0
#define LV_USE_GIF 0
#define LV_USE_PNG 0
#define LV_USE_BMP 0
#define LV_USE_QRCODE 0
#define LV_FONT_MONTSERRAT_14 1
#define LV_FONT_MONTSERRAT_16 1
// SquareLine 的 9.9MB 大字体需要开这个，否则 #error
#define LV_FONT_FMT_TXT_LARGE 1
#define LV_FONT_DEFAULT &lv_font_montserrat_14
#define LV_TXT_ENC LV_TXT_ENC_UTF8

#endif
