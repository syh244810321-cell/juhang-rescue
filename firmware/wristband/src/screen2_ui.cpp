#include "screen2_ui.h"
#include "wifi_ntp.h"  // 放到cpp里，只编译一次
#include "ws2812.h"    // led_off / led_set_r：开关 -> LED 逻辑放 src，抗 SquareLine 重导

void refreshScreen2NoTime()
{
    lv_label_set_text(ui_Label16, "--:--");
}
void refreshScreen2UI(time_t rawTime)
{
    struct tm *timeInfo = localtime(&rawTime);
    int hour  = timeInfo->tm_hour;
    int minute= timeInfo->tm_min;
    char timeBuf[20];
    snprintf(timeBuf, sizeof(timeBuf), "%02d:%02d", hour, minute);
    lv_label_set_text(ui_Label16, timeBuf);
}

// 开关 -> LED：勾选=绿灯亮，未勾选=灭。逻辑放 src，重导不会冲掉。
static void on_switch1_changed(lv_event_t * e)
{
    if(lv_event_get_code(e) != LV_EVENT_VALUE_CHANGED) return;
    if(lv_obj_has_state(ui_Switch1, LV_STATE_CHECKED))
        led_set_r(0, 255, 0);
    else
        led_off();
}

// 抗 SquareLine 重导：设置齿轮(ui_Image12) 是普通 lv_img，
// LVGL 的 lv_img_create 默认会清掉 LV_OBJ_FLAG_CLICKABLE，
// 而 SquareLine 仅给它加了 ADV_HITTEST、未加 CLICKABLE，
// 导致点击不会触发 LV_EVENT_CLICKED -> ui_event_Image12（应跳转 screen6 WiFi 页）永远不执行。
// 这里补上可点击标志；写在 src 模块里，重导不会被覆盖。
static void on_screen2_loaded(lv_event_t * e)
{
    (void)e;
    if (ui_Image12) lv_obj_add_flag(ui_Image12, LV_OBJ_FLAG_CLICKABLE);
}

void screen2_ensure_clicks(void)
{
    // 抗重导：把“开关 -> LED”的真实逻辑挂到 ui_Switch1
    // （在 ui_init 之后调用，控件已创建；即使 SquareLine 重导 ui_Screen2.c 也不会丢失）
    if(ui_Switch1) {
        lv_obj_add_event_cb(ui_Switch1, on_switch1_changed, LV_EVENT_ALL, NULL);
        // 按开关当前状态同步一次灯（默认未勾选则灭）
        if(lv_obj_has_state(ui_Switch1, LV_STATE_CHECKED)) led_set_r(0, 255, 0);
        else led_off();
    }
    // ui_init() 已创建 screen2，立即补一次
    if (ui_Image12) lv_obj_add_flag(ui_Image12, LV_OBJ_FLAG_CLICKABLE);
    // 每次进入 screen2 再补一次（防重导 / 懒加载丢标志）
    if (ui_Screen2) lv_obj_add_event_cb(ui_Screen2, on_screen2_loaded, LV_EVENT_SCREEN_LOADED, NULL);
}