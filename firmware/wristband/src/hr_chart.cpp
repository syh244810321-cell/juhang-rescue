#include "hr_chart.h"
#include "lvgl.h"
#include "ui.h"
#include "wifi_ntp.h"   // get_epoch_time()：与主屏同源的北京时间
#include <time.h>
#include <string.h>

// 心率趋势图：最近 5 分钟，每分钟一个点
// 数组从左到右：hr_buf[0] = 5 分钟前（最旧），hr_buf[4] = 最近 1 分钟（最新）
#define HR_POINTS 5
#define HR_MAX    200
// 当前这一分钟至少累计这么多有效采样（约 10 秒 @1Hz）才显示数字，
// 避免刚开机/单点毛刺就蹦出一个心率值。
#define HR_MIN_SAMPLES 10
// Y 轴刻度区宽度（需与 SquareLine 中 chart 的 Y 轴设置保持一致）
//   当前 SquareLine 配置：主 Y 轴 draw_size = 0，副 Y 轴 draw_size = 25
//   若以后在 SquareLine 里调整了 Y 轴刻度区宽度，需同步下面两个值
#define Y_AXIS_DRAW_LEFT  0
#define Y_AXIS_DRAW_RIGHT 25
// 未联网校时阈值：时间戳大于 2025-02-27 视为已 NTP 同步
#define NTP_VALID_TS 1740633600UL

static lv_chart_series_t * g_ser   = NULL;
static bool                g_ready = false;
static lv_coord_t          hr_buf[HR_POINTS] = {0};

// X 轴时间标签：与 5 个数据点一一对应（左旧右新）
static lv_obj_t * g_time_labels[HR_POINTS] = {NULL};
static char       g_time_str[HR_POINTS][8]  = {0};   // "HH:MM\0"

static int  hr_sum = 0;   // 本分钟心率累加
static int  hr_cnt = 0;   // 本分钟采样次数
// 是否已累计出一个“完整有效分钟”的平均。开机后/未测得有效数据前为 false，
// 此时 label20/label21 一律显示 "--"，避免一打开就显示脏值（如 100+）。
static bool g_haveValidMinute = false;
// 本分钟第一拍的时间戳（自首次有效采样起计 60 秒为“满一分钟”）。
// 以此对齐测量起点，避免墙钟 60s 定时器与测量不同步导致 label21 过早出现。
static uint32_t g_minuteStartMs = 0;

// 来自 heart_spo2.cpp（已按仪器标定），全局最新心率读数
extern uint16_t heart_data;

// 前向声明：结算“刚刚结束的这一分钟”，定义见下方 hr_complete_minute()
static void hr_complete_minute(void);

// 取“当前时间往前 offset_min 分钟”的 HH:MM；未同步时返回 "----"
static void hm_at_offset(int offset_min, char* buf, int n)
{
    time_t ts = (time_t)get_epoch_time() - (time_t)offset_min * 60;
    if ((unsigned long)ts <= NTP_VALID_TS) { snprintf(buf, n, "----"); return; }
    struct tm* t = localtime(&ts);
    if (!t) { snprintf(buf, n, "----"); return; }
    snprintf(buf, n, "%02d:%02d", t->tm_hour, t->tm_min);
}

// 把 5 个时间标签按 chart 的 5 个数据点真实 x 位置，居中贴到 chart 底部下方
static void layout_time_labels(void)
{
    if (!ui_Chart3) return;
    // 关键：屏幕初始化时 LVGL 尚未跑过布局，图表的真实坐标还是 (0,0)。
    // 强制先完成布局计算，才能拿到图表真正的位置；否则标签会被放到左上角。
    lv_obj_update_layout(ui_Chart3);
    lv_coord_t chart_x = lv_obj_get_x(ui_Chart3);      // 图表左上角，相对 screen3
    lv_coord_t chart_y = lv_obj_get_y(ui_Chart3);
    lv_coord_t cw      = lv_obj_get_width(ui_Chart3);
    lv_coord_t ch      = lv_obj_get_height(ui_Chart3);
    if (cw <= 0 || ch <= 0) return;

    // 绘图区左右缘 = chart 边缘 + 内边距 + 对应 Y 轴刻度区宽度
    //   左缘 = chart_x + pad_l + 主Y轴 draw_size
    //   右缘 = chart_x + cw - pad_r - 副Y轴 draw_size
    lv_coord_t pad_l      = lv_obj_get_style_pad_left(ui_Chart3, LV_PART_MAIN);
    lv_coord_t pad_r      = lv_obj_get_style_pad_right(ui_Chart3, LV_PART_MAIN);
    lv_coord_t plot_left  = chart_x + pad_l + Y_AXIS_DRAW_LEFT;
    lv_coord_t plot_right = chart_x + cw     - pad_r - Y_AXIS_DRAW_RIGHT;

    for (int i = 0; i < HR_POINTS; i++) {
        if (!g_time_labels[i]) continue;
        // 第 i 个数据点真实 x（LVGL 折线点均匀分布于绘图区）
        lv_coord_t px = plot_left + (plot_right - plot_left) * i / (HR_POINTS - 1);
        lv_coord_t lw = lv_obj_get_width(g_time_labels[i]);
        lv_coord_t abs_x = px - lw / 2;                // 让标签水平中心对准该点
        lv_coord_t abs_y = chart_y + ch + 6;           // chart 底部之下
        lv_obj_set_align(g_time_labels[i], LV_ALIGN_TOP_LEFT);
        lv_obj_set_pos(g_time_labels[i], abs_x, abs_y);
    }
}

// 时间标签被 LVGL 删除时（切屏清理 / 对象销毁），把对应指针置 NULL，
// 避免悬空指针导致后续重复创建或误访问已释放对象。
static void on_time_label_deleted(lv_event_t * e)
{
    lv_obj_t * obj = lv_event_get_target(e);
    for (int i = 0; i < HR_POINTS; i++) {
        if (g_time_labels[i] == obj) { g_time_labels[i] = NULL; break; }
    }
}

static void create_time_labels(void)
{
    for (int i = 0; i < HR_POINTS; i++) {
        if (g_time_labels[i]) continue;   // 已存在则不重建（首次创建）
        g_time_labels[i] = lv_label_create(ui_Screen3);
        lv_label_set_text(g_time_labels[i], "----");
        // 用 LVGL 默认字体，保证 ASCII 冒号/数字不乱码
        lv_obj_set_style_text_font(g_time_labels[i], LV_FONT_DEFAULT, LV_PART_MAIN | LV_STATE_DEFAULT);
        lv_obj_set_style_text_color(g_time_labels[i], lv_color_hex(0x000000), LV_PART_MAIN | LV_STATE_DEFAULT);
        lv_obj_set_style_text_opa(g_time_labels[i], 255, LV_PART_MAIN | LV_STATE_DEFAULT);
        // 对象被删除时自动清指针，配合 hr_chart_init 的 lv_obj_del 形成闭环，防悬空
        lv_obj_add_event_cb(g_time_labels[i], on_time_label_deleted, LV_EVENT_DELETE, NULL);
    }
    layout_time_labels();
}

// 进入 screen3 时重新初始化心率图。
// 关键：SquareLine 的 _ui_screen_change 在离开 screen3 时会 destroy 整个屏幕，
// 再次进入时 ui_Screen3_screen_init 会重建 ui_Chart3 并把 series 重置成 SquareLine 里的
// 静态数组 {0,10,20,40,80}。因此必须在每次 SCREEN_LOADED 时重新执行 hr_chart_init()，
// 把 series 的 Y 数据源重新指向我们的 hr_buf，否则图表永远停在静态占位数据、label20/21 不更新。
// （旧版 ui_Screen3.c 里写死过这个回调，重导时被 SquareLine 清掉，故放 src 里抗重导。）
static void on_screen3_loaded(lv_event_t * e)
{
    (void)e;
    hr_chart_init();
}

// 在 setup()（ui_init 之后）调用一次：ui_init 已预创建所有屏幕，ui_Screen3 非空，
// 挂上 SCREEN_LOADED 回调即可在每次进入心率页时自动重初始化。
void hr_chart_attach(void)
{
    if (ui_Screen3) lv_obj_add_event_cb(ui_Screen3, on_screen3_loaded, LV_EVENT_SCREEN_LOADED, NULL);
}

void hr_chart_init(void)
{
    if (!ui_Chart3) return;

    g_ready = false;
    g_ser   = NULL;
    g_minuteStartMs = 0;   // 新开界面：本分钟计时从头开始

    // 注：chart 的外观（格子 / 轴刻度 / 5 个点）保留 SquareLine 中的配置，这里只做功能绑定。
    // 仅修正 Y 轴数值范围以满足 0~200 的需求（不影响格子数量）。
    lv_chart_set_range(ui_Chart3, LV_CHART_AXIS_PRIMARY_Y, 0, HR_MAX);

    // 取得 SquareLine 已创建的 series，并把其 Y 数据源指向我们的缓冲
    g_ser = lv_chart_get_series_next(ui_Chart3, NULL);
    if (g_ser) {
        lv_chart_set_ext_y_array(ui_Chart3, g_ser, hr_buf);
    }

    // 关闭 X 轴（时间轴）原生的 "0 1 2 3 4" 标签和刻度线。
    // 时间统一由本模块的 g_time_labels 显示，避免与系统默认刻度重复出现。
    //   major_len / minor_len = 0  -> 去掉刻度线（时间轴底部的“横线”）
    //   label_en = false           -> 去掉 "0 1 2 3 4" 数字标签
    //   draw_size = 50             -> 保留底部空间，供自定义时间标签定位（不改变图表位置）
    // 左侧 Y 轴（PRIMARY_Y）与 SquareLine 格子保持原样，不受影响。
    lv_chart_set_axis_tick(ui_Chart3, LV_CHART_AXIS_PRIMARY_X, 0, 0, 0, 0, false, 50);

    // 进入 screen3 时，先删掉上一轮残留的时间标签再重建。
    // 关键：SquareLine 的 _ui_screen_change 是“复用屏幕对象、不 destroy 子对象”，
    // 若只把指针置 NULL 而不 lv_obj_del 旧对象，每次进出屏都会堆积一层 label，
    // 多层 HH:MM 精确重叠即表现为“底部时间重影”，且随使用次数越来越明显。
    for (int i = 0; i < HR_POINTS; i++) {
        if (g_time_labels[i]) {
            lv_obj_del(g_time_labels[i]);
            g_time_labels[i] = NULL;
        }
    }
    create_time_labels();

    // 初始化时间字符串：最左 = 4 分钟前，最右 = 当前
    for (int i = 0; i < HR_POINTS; i++) {
        hm_at_offset((HR_POINTS - 1 - i), g_time_str[i], sizeof(g_time_str[i]));
    }

    g_ready = true;
    // 首次进入（尚未测得任何有效分钟）时，先把两个平均标签置为 "--"，
    // 避免一打开就显示乱码/脏值（如 100+）。已有有效分钟则保留上次数值。
    if (!g_haveValidMinute) {
        if (ui_Label20) lv_label_set_text(ui_Label20, "--");
        if (ui_Label21) lv_label_set_text(ui_Label21, "--");
    }
    hr_chart_refresh();
}

// 由 main loop 约每秒调用一次：把当前心率累进本分钟统计，并按测量起点计满 60s 结算
void hr_chart_sample(void)
{
    // —— 本分钟累计 ——
    if (heart_data > 0) {
        if (hr_cnt == 0) g_minuteStartMs = millis();   // 本分钟第一拍：记录起点
        hr_sum += heart_data;
        hr_cnt++;
    }

    // —— label20 = 当前这一分钟的实时平均心率 ——
    // 必须已存在一个完整有效分钟(标记位)且本分钟已累计足够样本，才显示数字；
    // 否则（刚开机 / 没放手指 / 本分钟数据不足）—— 一律 "--"。
    if (ui_Label20) {
        if (g_haveValidMinute && hr_cnt >= HR_MIN_SAMPLES) {
            char buf[8];
            snprintf(buf, sizeof(buf), "%d", hr_sum / hr_cnt);
            lv_label_set_text(ui_Label20, buf);
        } else {
            lv_label_set_text(ui_Label20, "--");
        }
    }

    // —— 图表最右点（当前这一分钟）——
    // 正在测且有样本：显示本分钟实时平均；本分钟完全没测（未放指/无信号，heart_data==0 且本分钟从未累计）
    // 则把当前柱归零，避免停测后最右一根柱子残留上次的脏值（如误测出的 125）。
    bool liveEnough = (hr_cnt >= HR_MIN_SAMPLES) || (g_haveValidMinute && hr_cnt > 0);
    if (liveEnough) {
        int live = hr_sum / hr_cnt;
        if (live > HR_MAX) live = HR_MAX;
        if (live < 0)      live = 0;
        hr_buf[HR_POINTS - 1] = (lv_coord_t)live;
        hr_chart_refresh();
    } else if (heart_data == 0 && hr_cnt == 0) {
        if (hr_buf[HR_POINTS - 1] != 0) {
            hr_buf[HR_POINTS - 1] = 0;
            hr_chart_refresh();
        }
    }

    // —— 自本分钟第一拍起满 60s 即结算，把“刚刚结束这一分钟”推入历史 ——
    if (g_minuteStartMs != 0 && (millis() - g_minuteStartMs) >= 60000UL) {
        hr_complete_minute();
    }
}

// 结算“刚刚结束的这一分钟”：将其平均写入历史，并作为 label21（上一分钟）显示。
// 关键：label21 永远等于左移后的倒数第二根柱（hr_buf[HR_POINTS-2]），与图表完全一致。
//       满 60s 且样本足够时才算有效；无效分钟同样推进窗口、最右点记 0（表示“这一分钟没测到”）,
//       这样停测后图表会随每分钟左移逐渐被 0 覆盖、最终回落到全 0，而不是把最后一次的脏值（如125）永久残留。
static void hr_complete_minute(void)
{
    bool valid = (hr_cnt >= HR_MIN_SAMPLES);
    int  avg   = valid ? (hr_sum / hr_cnt) : 0;
    if (valid) {
        if (avg > HR_MAX) avg = HR_MAX;
        if (avg < 0)      avg = 0;
    }

    // 推进一分钟窗口：左移一格，最右点 = 本分钟值（无效则 0）
    for (int i = 0; i < HR_POINTS - 1; i++) {
        hr_buf[i] = hr_buf[i + 1];
        memcpy(g_time_str[i], g_time_str[i + 1], sizeof(g_time_str[0]));
    }
    hr_buf[HR_POINTS - 1] = valid ? (lv_coord_t)avg : 0;
    hm_at_offset(0, g_time_str[HR_POINTS - 1], sizeof(g_time_str[HR_POINTS - 1]));
    if (valid) g_haveValidMinute = true;

    // label21 = 上一分钟（左移后的倒数第二点）；从未测到或该点为 0 时显示 "--"
    if (ui_Label21) {
        int prev = hr_buf[HR_POINTS - 2];
        if (g_haveValidMinute && prev > 0) {
            char buf[8];
            snprintf(buf, sizeof(buf), "%d", prev);
            lv_label_set_text(ui_Label21, buf);
        } else {
            lv_label_set_text(ui_Label21, "--");
        }
    }

    // 重置本分钟统计，开启新的一分钟
    hr_sum = 0;
    hr_cnt = 0;
    g_minuteStartMs = 0;

    // 新一分钟开始：当前分钟暂无足够采样数据，先显示 --
    if (ui_Label20) lv_label_set_text(ui_Label20, "--");

    hr_chart_refresh();
}

// 由 main loop 周期性调用（兼容旧 60s 调用点）：仅做兜底结算。
// 真正的一分钟计时在 hr_chart_sample 内由 g_minuteStartMs 完成，此函数不会重复结算。
void hr_chart_minute_tick(void)
{
    if (g_minuteStartMs != 0 && (millis() - g_minuteStartMs) >= 60000UL) {
        hr_complete_minute();
    }
}

void hr_chart_refresh(void)
{
    // chart 被销毁（当前不在 screen3）时不刷新，避免访问已释放对象
    if (!ui_Chart3 || !g_ser) return;
    lv_chart_set_ext_y_array(ui_Chart3, g_ser, hr_buf);
    lv_chart_refresh(ui_Chart3);
    // 同步时间标签文字，并按当前文字宽度重新居中到对应数据点
    for (int i = 0; i < HR_POINTS; i++) {
        if (g_time_labels[i]) lv_label_set_text(g_time_labels[i], g_time_str[i]);
    }
    layout_time_labels();
}
