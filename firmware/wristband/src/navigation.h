#ifndef NAVIGATION_H
#define NAVIGATION_H

#include <lvgl.h>

// 网页下发目的地 → 高德地理编码 → 步行路径规划 → 在 screen5 显示：
//   目的地标记现由地图叠加层的水滴图标（红底“救”）绘制，地图上不再单独标注地名，
//   直接看地图即可（原 ui_Label68 / g_destLbl 侧边文字均已在迭代中移除）。
//   ui_Label72 = 预估路程（★ 2026-10-17：「预估时长」ui_Label40/ui_Label71 已整体删除，
//                 里程标签整体上移，避免与右下角“删除”按钮重合）
//   ui_Image1 / 21 / 22 / 23 / 24 = 直行 / 右拐 / 左拐 / 右掉头 / 左掉头
//   （这些转向图标已在 SquareLine 重新导出 Screen5 时删除，现由 TTS 语音播报转向，
//    函数 show_turn_icon/hide_all_turn_icons 已降级为空操作）
void navigation_start(void);      // setup() 调用一次：启动后台轮询任务
void navigation_refresh_ui(void); // 主循环 loop()（core1）每帧调用：刷新标签 / 转向图标
                                  // ★ ui_Label72 只允许在本函数（core1）里读写；core0 的导航任务不得调用 LVGL。
void navigation_cancel(void);     // 取消当前导航（清目标；标签由 core1 的 navigation_refresh_ui 复位隐藏）
void navigation_enqueue_command(const char* json); // MQTT 回调入队导航指令，由导航后台任务（core0）消费

extern volatile bool g_navActive; // 是否处于导航中（core0 写 / core1 读，故 volatile）

// ===== 地图模块（map_view）所需的完整路线几何（GCJ-02 双精度点） =====
// plan_walking_route() 会解析高德步行路线每个 step 的整条 polyline，拼接成全程点序列。
#define NAV_MAX_ROUTE_PTS 400
typedef struct { double lat, lng; } nav_pt_t;   // GCJ-02 坐标（高德坐标系）
// ★ 2026-10-14k：g_routePts 由 .bss 静态数组改为【PSRAM 动态分配】（6.4KB 内部 DRAM ⇒ PSRAM）。
//   在 navigation_start() 里分配；使用前必须判空（map_view 的绘制也一样）。
extern nav_pt_t* g_routePts;                    // 全程路线点（已连续拼接各 step 的 polyline，PSRAM）
extern int      g_routePtCount;                 // 实际点数
extern double   g_routeLatMin, g_routeLatMax, g_routeLngMin, g_routeLngMax; // 路线包围盒
extern bool     g_routeBBoxValid;               // 包围盒是否有效

// 目的地字段在 navigation.cpp 内为 static，地图屏(map_view)通过以下访问器读取
double      nav_dest_lat(void);
double      nav_dest_lng(void);
const char* nav_dest_name(void);
const char* nav_dest_addr(void);

#endif
