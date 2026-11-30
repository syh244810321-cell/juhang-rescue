#include "screen6_wifi.h"
#include "wifi_ntp.h"      // wifi_credentials_save：连接成功后持久化凭据
#include "brightness.h"    // setBrightnessPercent / saveBrightness / getBrightnessPercent
#include <WiFi.h>
#include <Arduino.h>
#include <string.h>

// ===================== 状态 =====================
#define WIFI_SCAN_MAX 24
static char     g_ssidList[WIFI_SCAN_MAX][33];
static int      g_ssidCount = 0;
static bool     g_scanActive = false;          // 异步扫描进行中
static bool     g_popupOpen  = false;          // container1/2 弹窗可见
static bool     g_errShowing = false;          // 密码框正处于"错误提示"态
static uint32_t g_errTick    = 0;              // 错误提示出现的时间戳（用于 1 秒后自动消失）
static bool     g_scanDisabledReconnect = false; // 扫描期间临时关闭了自动重连，扫完需恢复
static char     g_selectedSsid[33] = {0};      // 当前 roller 选中的 SSID
static char     g_lastPass[64]     = {0};      // 最近一次“连接”按钮使用的密码（成功后写入 NVS）
static bool     g_userDisconnected = false;    // 用户手动“断开连接”后置位：抑制 net_task 自动重连，直到再次主动连接

enum { CONN_IDLE, CONN_CONNECTING };
static uint8_t  g_connState = CONN_IDLE;
static uint32_t g_connStartTick = 0;
static bool     g_connAttempted = false;       // 本次弹窗内已点过“连接”（成功兜底用）
static uint32_t g_failFirstTick = 0;           // 失败态首次出现的时刻（0=当前不在失败态）
static uint8_t  g_failKind      = 0;           // 最近一次失败类型：1=认证失败 2=未找到网络

// —— 为什么不能“一看到失败态就报错”（本文件历史 bug 的根因）——
// ESP32 的 WiFi.status() 在 WiFi.begin() 之后并不会立刻变成“连接中”：
//   ① 头几百毫秒可能仍返回上一次连接/扫描遗留的旧状态；
//   ② radio 刚从扫描态切回 station 态时，底层首次尝试极易先报一次
//      WIFI_REASON_NO_AP_FOUND(→WL_NO_SSID_AVAIL) 或握手超时(→WL_CONNECT_FAILED)，
//      随后 autoReconnect 会自动重试并真正连上。
// 旧代码在第一帧读到这种瞬时失败态就判定失败、把 g_connState 置回 CONN_IDLE，
// 于是出现“明明连上了，却弹出‘网络不可用’且弹窗一直不关”的现象。
// 修法：宽限期内只认成功；之后失败态必须持续 FAIL_CONFIRM_MS 才算真失败。
static const uint32_t CONN_GRACE_MS   = 2000;   // 宽限期：这段时间内忽略一切失败态
static const uint32_t FAIL_CONFIRM_MS = 4000;   // 失败态需持续这么久才判定（留足底层自动重试时间）
static const uint32_t CONN_TIMEOUT_MS = 15000;  // 总超时

// ===================== 弹窗 =====================
// 点开网络列表中的某一项时，按“该项是否就是当前已连的网络”分流：
//   ① 是已连网络 → 弹“断开连接”对话框(container4)，label78 显示该 WiFi 名；
//   ② 否（或未连） → 弹“连接”对话框(container2)，输入密码连接（原逻辑）。
static void wifi_ui_open_popup(void)
{
    bool isConnectedToThis =
        (WiFi.status() == WL_CONNECTED) && (WiFi.SSID() == g_selectedSsid);

    if(isConnectedToThis) {
        // —— 断开连接对话框 ——
        lv_label_set_text(ui_Label78, g_selectedSsid[0] ? g_selectedSsid : "未知网络");
        lv_obj_clear_flag(ui_Container1, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(ui_Container4, LV_OBJ_FLAG_HIDDEN);
        g_popupOpen = true;
        Serial.printf("[WiFi] 弹出“断开连接”对话框 SSID=%s\n", g_selectedSsid);
        return;
    }

    // —— 连接对话框（原逻辑） ——
    lv_label_set_text(ui_Label54, g_selectedSsid[0] ? g_selectedSsid : "未知网络");
    lv_textarea_set_password_mode(ui_TextArea3, true);
    lv_textarea_set_text(ui_TextArea3, "");
    lv_obj_set_style_text_color(ui_TextArea3, lv_color_hex(0x808080), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_clear_flag(ui_Container1, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(ui_Container2, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(ui_Keyboard2, LV_OBJ_FLAG_HIDDEN);
    g_popupOpen = true;
    g_errShowing = false;
    g_connAttempted = false;
}

static void wifi_ui_close_popup(void)
{
    lv_obj_add_flag(ui_Container1, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(ui_Container2, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(ui_Container4, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(ui_Keyboard2, LV_OBJ_FLAG_HIDDEN);
    g_popupOpen = false;
    g_connAttempted = false;
}

// 用红色明文在密码框提示错误（临时关闭密码遮罩）
static void wifi_ui_show_error(const char* msg)
{
    lv_textarea_set_password_mode(ui_TextArea3, false);
    lv_textarea_set_text(ui_TextArea3, msg);
    lv_obj_set_style_text_color(ui_TextArea3, lv_color_hex(0xFF0000), LV_PART_MAIN | LV_STATE_DEFAULT);
    g_errShowing = true;
    g_errTick    = millis();   // 记录出现时刻，供 1 秒后自动消失
}

// 把密码框恢复成干净的输入态（灰色、遮罩、清空）
static void wifi_ui_reset_password_box(void)
{
    lv_textarea_set_password_mode(ui_TextArea3, true);
    lv_textarea_set_text(ui_TextArea3, "");
    lv_obj_set_style_text_color(ui_TextArea3, lv_color_hex(0x808080), LV_PART_MAIN | LV_STATE_DEFAULT);
    g_errShowing = false;
}

// ===================== 连接 =====================
// 连接成功的统一收尾：清错误提示 → 关弹窗 → 存凭据 → 立刻刷新状态标签。
// 状态机分支与“成功兜底”分支都走这里，保证行为一致、不会漏关弹窗。
static void wifi_ui_on_connected(void)
{
    g_connState     = CONN_IDLE;
    g_failFirstTick = 0;
    g_failKind      = 0;
    if(g_errShowing) wifi_ui_reset_password_box();   // 抹掉误报残留的红字
    wifi_ui_close_popup();                            // 成功 → 直接结束弹窗
    wifi_credentials_save(g_selectedSsid, g_lastPass);// 记住该网络，下次开机自动连
    wifi_set_autoconnect(true);                       // 确认连接成功：允许后续掉线自动重连
    lv_label_set_text(ui_Label45, "已连接");
    // Label47 显示“实际连上的网络”，以 WiFi.SSID() 为准（不是 roller 里选中的那个）。
    // 注意：WiFi.SSID() 返回临时 String，必须先存到局部变量再取 c_str()，否则悬垂指针。
    String curSsid = WiFi.SSID();
    lv_label_set_text(ui_Label47, curSsid.length() ? curSsid.c_str() : g_selectedSsid);
    Serial.printf("[WiFi] 连接成功 SSID=%s IP=%s\n",
                  WiFi.SSID().c_str(), WiFi.localIP().toString().c_str());
}

static void wifi_ui_start_connect(const char* ssid, const char* pass)
{
    if(!ssid || !*ssid) return;
    // 扫描与连接共用 radio：若扫描还在跑，先收尾，否则两者互相打断
    if(g_scanActive) {
        WiFi.scanDelete();
        g_scanActive = false;
    }
    // 扫描期间会临时关掉自动重连（见 wifi_ui_trigger_scan），连接前必须恢复——
    // 底层首次 NO_AP_FOUND 后的自动重试全靠它，不恢复就真的一次失败到底了
    g_scanDisabledReconnect = false;
    WiFi.setAutoReconnect(true);
    // 手动连接不持久化，避免错误密码写入 flash 顶掉原可用网络
    WiFi.persistent(false);
    // 在 loop 上下文(core1)调用 WiFi.begin，安全（不会触发 Invalid mbox）
    wifi_apply_static_dns();   // 手动连接同样先设静态 DNS，避免路由器 DNS 解析失败
    WiFi.begin(ssid, pass);
    g_userDisconnected = false;   // 任何主动连接都解除“手动断开”抑制
    wifi_set_autoconnect(true);   // 主动连接即代表“打算连这个网络”，允许后续掉线自动重连
    g_connState     = CONN_CONNECTING;
    g_connStartTick = millis();
    g_failFirstTick = 0;
    g_failKind      = 0;
    Serial.printf("[WiFi] 开始连接 SSID=%s\n", ssid);
}

// ===================== 扫描 =====================
// 防“扫描失败”：ESP32 的 station 与扫描共用 radio，若 station 正处于连接/重连中
// （典型场景：曾连过网、断网后重启 → 开机 WiFi.begin 一直在尝试连保存的网络），
// scanNetworks() 会启动失败、scanComplete() 直接返回 -2。
// 解决：扫描前先断开并临时关闭自动重连让 radio 空闲；扫完再恢复。
static void wifi_ui_trigger_scan(void)
{
    if(g_scanActive) return;
    g_scanActive = true;   // 先置位，锁住 net_task 的 WiFi.reconnect()（is_busy 据此判断），避免抢连打断扫描
    if(WiFi.scanComplete() >= 0) WiFi.scanDelete();  // 清掉上一次残留结果
    g_ssidCount = 0;
    lv_roller_set_options(ui_Roller1, "正在扫描...", LV_ROLLER_MODE_NORMAL);
    // 未连接态扫描：先断开并临时关闭自动重连，避免 radio 被连接抢占导致扫描直接失败
    if(WiFi.status() != WL_CONNECTED) {
        WiFi.setAutoReconnect(false);
        WiFi.disconnect();
        g_scanDisabledReconnect = true;
    }
    int16_t r = WiFi.scanNetworks(true);             // 异步扫描，不阻塞 UI
    if(r == -2) {                                    // 极端情况仍未启动，断开后重试一次
        WiFi.disconnect();
        WiFi.scanNetworks(true);
    }
}

// ===================== 事件回调 =====================
static void on_slider_event(lv_event_t * e)
{
    lv_event_code_t c = lv_event_get_code(e);
    if(c == LV_EVENT_VALUE_CHANGED) {
        setBrightnessPercent(lv_slider_get_value(ui_Slider3));
    } else if(c == LV_EVENT_RELEASED) {
        saveBrightness();
    }
}

// roller 两步式交互：滑动(drag)=预选（仅移动高亮，不弹窗），点击当前已选项=确认并弹窗。
// 判定“确认”的双保险：
//   ① 按压前选中的行 == 松开时选中的行：说明点的是当前已选项，而非滑动/换到别的项；
//   ② 手势方向为 LV_DIR_NONE（纯点击，非纵向滑动）。
// 只要发生真实滑动（换到别的行 或 纵向手势），就只停留在预选，绝不弹窗。
// 这样即使手指在滑动 slider 时滑到 roller 区域、或只是小幅滑动，也不会误弹窗。
static int g_rollerPressIndex = -1;   // 按压瞬间 roller 选中的行

static void on_roller_event(lv_event_t * e)
{
    lv_event_code_t c = lv_event_get_code(e);

    if(c == LV_EVENT_PRESSED) {
        g_rollerPressIndex = lv_roller_get_selected(ui_Roller1);
    } else if(c == LV_EVENT_VALUE_CHANGED) {
        // 选中项变化（滑动/点别的项）：持续记为“预选 SSID”，不开弹窗
        int sel = lv_roller_get_selected(ui_Roller1);
        if(sel >= 0 && sel < g_ssidCount && g_ssidCount > 0) {
            strncpy(g_selectedSsid, g_ssidList[sel], sizeof(g_selectedSsid) - 1);
            g_selectedSsid[sizeof(g_selectedSsid) - 1] = 0;
        }
    } else if(c == LV_EVENT_CLICKED) {
        int cur = lv_roller_get_selected(ui_Roller1);
        lv_indev_t * indev = lv_indev_get_act();
        lv_dir_t dir = indev ? lv_indev_get_gesture_dir(indev) : LV_DIR_NONE;
        // 同时满足“选中项未变”且“纯点击(无纵向手势)”才确认弹窗
        if(cur == g_rollerPressIndex && dir == LV_DIR_NONE && g_ssidCount > 0) {
            wifi_ui_open_popup();
        }
        // 否则（滑动换项 或 纵向手势）= 预选，不弹窗
    }
}

static void on_label55_clicked(lv_event_t * e)   // “取消”关闭按钮
{
    if(lv_event_get_code(e) != LV_EVENT_CLICKED) return;
    wifi_ui_close_popup();
}

// ui_Container1 暗色遮罩：点它关闭弹窗（点弹窗外部 = 取消，标准模态交互）
static void on_popup_backdrop_clicked(lv_event_t * e)
{
    if(lv_event_get_code(e) != LV_EVENT_CLICKED) return;
    wifi_ui_close_popup();
}

// ui_Container2 对话框本体：吞掉对话框内空白区域的点击，
// 阻止冒泡到遮罩触发“关闭”，同时也不穿透到下面的控件
static void on_popup_dialog_clicked(lv_event_t * e)
{
    if(lv_event_get_code(e) != LV_EVENT_CLICKED) return;
    lv_event_stop_bubbling(e);
}

static void on_button2_clicked(lv_event_t * e)   // “连接”按钮
{
    if(lv_event_get_code(e) != LV_EVENT_CLICKED) return;
    // 若上次是错误提示，先恢复为干净的密码输入态，避免把"密码错误"当密码拼接
    if(g_errShowing) wifi_ui_reset_password_box();
    const char* pw = lv_textarea_get_text(ui_TextArea3);
    strncpy(g_lastPass, (pw && *pw) ? pw : "", sizeof(g_lastPass) - 1);
    g_lastPass[sizeof(g_lastPass) - 1] = 0;
    g_connAttempted = true;      // 标记本次弹窗已发起连接，供成功兜底判定
    wifi_ui_start_connect(g_selectedSsid, (pw && *pw) ? pw : "");
    lv_obj_add_flag(ui_Keyboard2, LV_OBJ_FLAG_HIDDEN);   // 连接同时收起键盘
}

static void on_textarea_event(lv_event_t * e)    // 点密码框弹出键盘
{
    lv_event_code_t c = lv_event_get_code(e);
    if(c == LV_EVENT_FOCUSED || c == LV_EVENT_CLICKED) {
        lv_obj_clear_flag(ui_Keyboard2, LV_OBJ_FLAG_HIDDEN);
    }
}

// container4 “断开连接”按钮：用户主动遗忘该网络。
// 无论当前是否恰好处于连接态（“断开”这个动作本身就代表用户不要这个网络了），
// 都一律：关自动重连 + 断开 + 清凭据 + 抑制 net_task 自动重连，确保本次会话与重启后都不再连回。
static void on_button3_clicked(lv_event_t * e)
{
    if(lv_event_get_code(e) != LV_EVENT_CLICKED) return;
    String cur = WiFi.SSID();
    WiFi.setAutoReconnect(false);              // 断开后不要自动重连回来
    // 关键：eraseap=true 擦掉 ESP-IDF 自己那份 NVS(sta) 配置块。光清我们自己的
    // Preferences 不够——开机 net_task 的 WiFi.reconnect() 会读这份残留配置连回旧网络。
    WiFi.disconnect(false, true);             // false=不关射频；true=擦除 NVS 中保存的 AP 配置
    g_userDisconnected = true;                 // 抑制 net_task 的自动重连，保持离线直到再次主动连接
    wifi_credentials_clear();                  // 抹掉我们保存的该网络凭据（含 NVS）
    wifi_set_autoconnect(false);               // 关闭“应维持连接”开关，开机阶段也不许偷偷重连
    WiFi.setAutoReconnect(false);              // 再次确保驱动级自动重连关闭（防扫描完成把它重新打开）
    Serial.printf("[WiFi] 手动断开 SSID=%s（已彻底遗忘该网络）\n", cur.length() ? cur.c_str() : "?");
    // 立即给用户反馈：esp_wifi_disconnect() 是异步的，WiFi.status() 要几百毫秒才回落到
    // WL_DISCONNECTED；这里先把状态标签强制置为“未连接”，避免“按了没反应”的错觉。
    g_connState = CONN_IDLE;
    lv_label_set_text(ui_Label45, "未连接");
    lv_label_set_text(ui_Label47, "");
    wifi_ui_close_popup();
}

// container4 “取消”标签：仅关闭弹窗，不做任何网络操作
static void on_label77_clicked(lv_event_t * e)
{
    if(lv_event_get_code(e) != LV_EVENT_CLICKED) return;
    wifi_ui_close_popup();
}

static void on_screen6_shown(lv_event_t * e)
{
    if(lv_event_get_code(e) != LV_EVENT_SCREEN_LOADED) return;
    wifi_ui_trigger_scan();
}

// ===================== 4G 移动网络（已改为常驻，无开关） =====================
// 2026-10-06：DX-CT511N 是 4G + GPS 二合一模块，4G 与 GPS 共用同一路供电与同一个
// PWRKEY。原 switch4 一旦关掉，GPS 会跟着断电，导致定位长期 FAIL。故移除手动开关，
// 改为 cellular 开机自动上电常驻；本界面只保留一行状态文字。
// 说明：不改 SquareLine 生成的 ui_Screen6.c，只在此隐藏控件，重新导出 UI 也不会丢。

// ===================== 初始化（setup 中调用一次） =====================
void screen6_wifi_init(void)
{
    // 亮度滑块 ui_Slider3：初值取已保存亮度，拖动实时调光、松手落盘
    lv_slider_set_value(ui_Slider3, getBrightnessPercent(), LV_ANIM_OFF);
    lv_obj_add_event_cb(ui_Slider3, on_slider_event, LV_EVENT_ALL, NULL);

    // roller 只显示上中下三行
    lv_roller_set_visible_row_count(ui_Roller1, 3);

    // WiFi roller / 弹窗按钮 / 密码框 / 键盘关联
    lv_obj_add_event_cb(ui_Roller1, on_roller_event, LV_EVENT_ALL, NULL);
    lv_obj_add_event_cb(ui_Label55, on_label55_clicked, LV_EVENT_ALL, NULL);
    lv_obj_add_event_cb(ui_Button2, on_button2_clicked, LV_EVENT_ALL, NULL);
    lv_obj_add_event_cb(ui_TextArea3, on_textarea_event, LV_EVENT_ALL, NULL);
    lv_keyboard_set_textarea(ui_Keyboard2, ui_TextArea3);

    // —— 弹窗模态化（关键修复）——
    // SquareLine 默认把 Container1/Container2 的 CLICKABLE 清掉了，导致弹窗不拦截点击，
    // 点击会穿透到下面的 Button4 / Slider3 / Roller1 等控件。
    // 这里强制开启遮罩与对话框的可点击，并给“取消”标签(Label55)补上 CLICKABLE，
    // 使其能正常接收点击而不再穿透到下方的 Button4。
    lv_obj_add_flag(ui_Container1, LV_OBJ_FLAG_CLICKABLE);   // 暗色遮罩：拦截点击 + 点外部关闭
    lv_obj_add_flag(ui_Container2, LV_OBJ_FLAG_CLICKABLE);   // 对话框本体：拦截空白区点击
    lv_obj_add_flag(ui_Label55,   LV_OBJ_FLAG_CLICKABLE);    // “取消”标签默认不可点击，需显式开启
    lv_obj_add_event_cb(ui_Container1, on_popup_backdrop_clicked, LV_EVENT_ALL, NULL);
    lv_obj_add_event_cb(ui_Container2, on_popup_dialog_clicked,   LV_EVENT_ALL, NULL);

    // —— container4（断开连接对话框）模态化 ——
    // 与 container2 同理：强制开启可点击 + 内部点击阻止冒泡，避免穿透到下方控件。
    lv_obj_add_flag(ui_Container4, LV_OBJ_FLAG_CLICKABLE);   // 对话框本体：拦截空白区点击
    lv_obj_add_flag(ui_Label77,   LV_OBJ_FLAG_CLICKABLE);    // “取消”标签默认不可点击，需显式开启
    lv_obj_add_event_cb(ui_Container4, on_popup_dialog_clicked, LV_EVENT_ALL, NULL);   // 内部点击阻止冒泡到遮罩
    lv_obj_add_event_cb(ui_Button3,  on_button3_clicked,     LV_EVENT_ALL, NULL);      // “断开连接”
    lv_obj_add_event_cb(ui_Label77,  on_label77_clicked,     LV_EVENT_ALL, NULL);      // “取消”

    // 进入 screen6 时自动扫描一次
    lv_obj_add_event_cb(ui_Screen6, on_screen6_shown, LV_EVENT_SCREEN_LOADED, NULL);

    // 4G/GPS 模块已改为开机自动上电常驻，手动开关不再需要：
    // 隐藏 switch4，并把旁边的「4G通讯」标签改为常驻状态提示。
    lv_obj_add_flag(ui_Switch4, LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(ui_Label73, "4G通讯常驻");
}

// ===================== 每帧任务（loop 中调用） =====================
void screen6_wifi_task(void)
{
    // 1) 异步扫描结果轮询
    if(g_scanActive) {
        int16_t n = WiFi.scanComplete();
        if(n >= 0) {
            g_ssidCount = 0;
            String opts;
            for(int i = 0; i < n && g_ssidCount < WIFI_SCAN_MAX; i++) {
                String s = WiFi.SSID(i);
                if(s.length() == 0) continue;
                strncpy(g_ssidList[g_ssidCount], s.c_str(), 32);
                g_ssidList[g_ssidCount][32] = 0;
                if(g_ssidCount > 0) opts += '\n';
                opts += s;
                g_ssidCount++;
            }
            if(g_ssidCount == 0) opts = "附近无WiFi";
            lv_roller_set_options(ui_Roller1, opts.c_str(), LV_ROLLER_MODE_NORMAL);
            WiFi.scanDelete();
            g_scanActive = false;
            if(g_scanDisabledReconnect) {          // 恢复自动重连（但用户刚手动断开/本就不该连则保持关闭，避免驱动把旧网络拉回）
                if(!g_userDisconnected && wifi_is_autoconnect_enabled()) WiFi.setAutoReconnect(true);
                g_scanDisabledReconnect = false;
            }
        } else if(n == -2) {   // 扫描失败
            lv_roller_set_options(ui_Roller1, "扫描失败", LV_ROLLER_MODE_NORMAL);
            WiFi.scanDelete();
            g_scanActive = false;
            if(g_scanDisabledReconnect) {          // 恢复自动重连（但用户刚手动断开/本就不该连则保持关闭，避免驱动把旧网络拉回）
                if(!g_userDisconnected && wifi_is_autoconnect_enabled()) WiFi.setAutoReconnect(true);
                g_scanDisabledReconnect = false;
            }
        }
    }

    // 2) 连接状态机（失败判定必须“确认”，不能看一眼瞬时状态就下结论，原因见文件顶部注释）
    if(g_connState == CONN_CONNECTING) {
        wl_status_t st   = WiFi.status();
        uint32_t elapsed = millis() - g_connStartTick;

        if(st == WL_CONNECTED) {
            wifi_ui_on_connected();                 // 成功：关弹窗 + 存凭据
        }
        else if(elapsed < CONN_GRACE_MS) {
            // 宽限期：begin() 刚发出，status() 可能还是上一次的残留值，一律不判失败
        }
        else {
            uint8_t kind = 0;
            if     (st == WL_CONNECT_FAILED) kind = 1;   // 认证失败 / 握手超时
            else if(st == WL_NO_SSID_AVAIL)  kind = 2;   // 没扫到该 SSID

            if(kind) {
                if(g_failFirstTick == 0) {
                    g_failFirstTick = millis();
                    Serial.printf("[WiFi] 出现失败态(%s)，等待底层自动重试...\n",
                                  kind == 1 ? "认证失败" : "未找到网络");
                }
                g_failKind = kind;                       // 记住最近一次失败类型
            }
            // 中间态(WL_DISCONNECTED/WL_IDLE_STATUS)不清零 g_failFirstTick：
            // 底层重试时会在 失败↔断开 之间反复横跳，清零就永远确认不了，只能干等总超时。

            bool confirmed = (g_failFirstTick != 0) && (millis() - g_failFirstTick > FAIL_CONFIRM_MS);
            bool timeout   = (elapsed > CONN_TIMEOUT_MS);

            if(confirmed || timeout) {
                g_connState = CONN_IDLE;
                const char* msg = (g_failKind == 1) ? "密码错误"
                                : (g_failKind == 2) ? "网络不可用"
                                                    : "连接超时";
                Serial.printf("[WiFi] 连接失败：%s (status=%d, 耗时%lums)\n",
                              msg, (int)st, (unsigned long)elapsed);
                wifi_ui_show_error(msg);
                g_failFirstTick = 0;
                g_failKind      = 0;
            }
        }
    }
    // 2b) 成功兜底：万一状态机因任何原因提前退回 IDLE（历史 bug 正是误判失败后退出），
    //     只要本次点过“连接”、弹窗还开着、且当前连上的确实是目标网络，就补做一次成功收尾。
    //     没有这层兜底，就会出现“已连上但弹窗永远不关”。
    else if(g_popupOpen && g_connAttempted && WiFi.status() == WL_CONNECTED
            && (g_selectedSsid[0] == 0 || WiFi.SSID() == g_selectedSsid)) {
        wifi_ui_on_connected();
    }

    // 3) 错误提示自动消失：恢复为干净的密码输入态，弹窗保持打开便于重输。
    //    失败判定本身要等数秒，提示若只停 1 秒容易被错过，这里给 2.5 秒。
    if(g_errShowing && (millis() - g_errTick > 2500)) {
        wifi_ui_reset_password_box();
    }

    // 4) 连接状态标签刷新（每帧）
    if(WiFi.status() == WL_CONNECTED) {
        lv_label_set_text(ui_Label45, "已连接");
        // 权威来源是 WiFi.SSID()（当前实际关联的 AP），而不是 roller 选中项 g_selectedSsid：
        // 二者会在“选了 A 却仍连着 B”“开机自动连”“自动重连到其它网络”等情况下不一致。
        // 同样必须先落到局部 String，避免临时对象析构后 c_str() 悬垂。
        String curSsid = WiFi.SSID();
        lv_label_set_text(ui_Label47, curSsid.length() ? curSsid.c_str() : "");
    } else if(g_connState == CONN_CONNECTING) {
        lv_label_set_text(ui_Label45, "连接中...");     // 连接要数秒，给个明确反馈
        lv_label_set_text(ui_Label47, g_selectedSsid);
    } else {
        lv_label_set_text(ui_Label45, "未连接");
        lv_label_set_text(ui_Label47, "");
    }
}

bool wifi_ui_is_busy(void)
{
    // 扫描进行中也不让 net_task 抢连（WiFi.reconnect 会打断正在跑的扫描导致 -2 “扫描失败”）
    return g_popupOpen || (g_connState == CONN_CONNECTING) || g_scanActive;
}

// 供 net_task 查询：用户是否刚刚手动“断开连接”。置位期间暂停自动重连，
// 使“断开”真正生效（否则弹窗关掉后 net_task 会在冷却结束把网络又连回去）。
bool wifi_ui_user_disconnected(void)
{
    return g_userDisconnected;
}
