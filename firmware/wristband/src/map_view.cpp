// 地图屏：无 Key 高德瓦片（HTTP）瓦片式地图
//
// 设计要点（升级自原先的「高德静态图 HTTPS」方案）：
//  - 瓦片源 = 高德公开瓦片服务器（无需 Web 服务 Key、走明文 HTTP）：
//      http://wprd01.is.autonavi.com/appmaptile?lang=zh_cn&size=1&style=7&x={x}&y={y}&z={z}&ppt=1
//    已实测可用（HTTP 200，返回 PNG，magic 89504e47）。明文 HTTP 彻底避开之前
//    WiFiClientSecure 的 SSL 内存尖峰与静态图 Key/配额失败模式。
//  - 瓦片数学用标准 Web Mercator slippy 公式（与参考项目 esp32mabiao 一致）：
//      lon2tile = (lon+180)/360 * (1<<z)
//      lat2tile = (1 - ln(tan+1/cos)/π)/2 * (1<<z)
//    瓦片 256×256，GCJ-02 坐标系，与 GPS 经 wgs84_to_gcj02 转换后同源 → 无偏移。
//  - core0 的 map_task 负责：计算可视区所需瓦片 → 逐个 HTTP 拉取 → lodepng 解码为
//    RGB565 存入 PSRAM 瓦片缓存（整数 zoom，命中缓存则跳过）。
//    ★ lodepng 内部分配器经 LODEPNG_NO_COMPILE_ALLOCATORS 强制走 heap_caps(SPIRAM)，
//      避免大块 RGBA 占满 No-PSRAM 的 DRAM（本项目 OOM 历史教训）。
//  - core1 的 map_view_refresh 负责：手势（单指平移 / 缩放滑块 / 双指捏合可选）
//    → 改视图 → 用缓存瓦片合成视口（只拷贝，廉价）→ 叠加自身蓝点 / 目标红点 / 矢量路线。
//  - 缩放改由 SquareLine 滑块 ui_Slider1 驱动：初始停在中间=市区比例，向任一端拖动即放大/缩小，松手不回弹。
//    关键改良：拖动滑块/捏合时**不对整数 zoom 立即重拉瓦片**，而是对当前底图做 LVGL 缩放变换(transform)
//    做实时预览——地图随手指平滑放大缩小、绝不黑屏；仅当目标 zoom 瓦片全部就绪才“无缝切档”。
//    （见 handle_gestures / map_view_refresh 的缩放预览与切档逻辑）。FT6206 双指同半屏识别不了双点，
//    故捏合仅作加分项；双指/单指拖动滑块时由 touch_on_control() 跳过地图平移，避免误触。
//  - 全程不碰 SquareLine 生成的 UI，也不碰 TFT 显示驱动。

#include "map_view.h"
#include "navigation.h"     // g_navActive / g_routePts / g_routePtCount / g_routeBBoxValid / nav_dest_*
#include "gps.h"           // g_gps_lat / g_gps_lng / g_gps_fix / wgs84_to_gcj02 / AMAP_KEY(留作调试备用)
#include <lvgl.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <esp_heap_caps.h>
// lodepng 在 src/lodepng.c 以 C 编译（C 链接）；此处用 extern "C" 声明以匹配符号，
// 避免 C++ 名字改编（mangling）导致链接时 undefined reference。
extern "C" unsigned lodepng_decode32(unsigned char** out, unsigned* w, unsigned* h,
                                     const unsigned char* in, size_t insize);

// ★ 强制 lodepng 内部分配走 PSRAM（见文件头说明）。需在 platformio.ini 加
//   -DLODEPNG_NO_COMPILE_ALLOCATORS，使 lodepng.c 不再自带分配器，改由本 TU 提供。
extern "C" void* lodepng_malloc(size_t size)
{
    if (size == 0) return nullptr;
    return heap_caps_malloc(size, MALLOC_CAP_SPIRAM);
}
extern "C" void lodepng_free(void* ptr)
{
    if (ptr) heap_caps_free(ptr);
}
extern "C" void* lodepng_realloc(void* ptr, size_t new_size)
{
    // ESP-IDF 的 heap_caps_realloc 内部已知旧块大小，可正确保留内容
    return heap_caps_realloc(ptr, new_size, MALLOC_CAP_SPIRAM);
}

// 地图屏专用中文字体（见本文件头说明）：默认 LVGL 字体无汉字字形会把中文画成方块。
// 该字库由 STXIHEI.TTF 经 lv_font_conv 生成（src/ui_font_map.c，仅含本屏用到的 ~27 个汉字 + ASCII），
// 为新增文件，不改动 SquareLine 产物。
LV_FONT_DECLARE(ui_font_map);

#include <math.h>
#include <string.h>
#include "psram_alloc.h"    // 大缓冲统一分配（优先 PSRAM）
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include "mem_diag.h"       // 2026-10-15c：任务栈水位取证登记（纯诊断）

// 与 navigation / wifi_ntp 共用：串行化跨核网络访问，避免 SSL/HTTP 内存竞争
extern SemaphoreHandle_t g_netMutex;

// 屏幕分辨率（与 main.cpp 的 screenWidth/Height 一致）
#define MAP_W 320
#define MAP_H 240

// 瓦片尺寸（高德标准 256×256）
#define TILE_SIZE 256
// 瓦片缓存槽数：可视区最多 3×2=6 块。
// ★ 2026-10-13 由 12 提到 20：实测 12 槽在「z5 → z7 → z10」来回缩放时被撑满并按轮转淘汰，
//   导致同一块 z5 瓦片 30 秒后重复下载（26,12 z5 @85.7s 与 @116.1s）。
//   20 槽可同时容纳三级（6×3=18）。（20 × 256×256×2 = 2.5MB PSRAM）
#define TILE_CACHE_N 20

// 缩放范围与默认（整数 zoom，slippy 瓦片只认整数）
#define ZOOM_MIN 3                  // 最缩小：全国/东亚级（拉到底应能看到全国）
#define ZOOM_MAX 18                 // 最放大：楼栋级
#define ZOOM_DEF 13                 // 默认：市区比例，滑块停在中间即此级别
#define ZOOM_CHINA 5                // 无定位时以“中国地理中心+省级缩放”打开，能看见每个省的大小
// 幂曲线指数：使“滑块中间=默认级别(ZOOM_DEF=市区)、左端=全国(ZOOM_MIN)、右端=楼栋级(ZOOM_MAX)”。
// 由 pow(0.5, K) = (ZOOM_DEF-ZOOM_MIN)/(ZOOM_MAX-ZOOM_MIN) 解出（本例 ZOOM_DEF=13 → K≈0.585）。
#define ZOOM_CURVE_K 0.585f

// 自身定位标记（画布绘制的水滴图标）：画布尺寸与“水滴尖端”在画布内的局部坐标
#define DEV_W 30
#define DEV_H 40
#define DEV_TIP_X 15                // 水滴尖端（指向定位点）距画布左/上边的像素
#define DEV_TIP_Y 39

// 拉图节流的去抖 / 最小间隔 / 停手判定（明文 HTTP 无 Key 配额，可略激进）
// ★ 2026-10-13 实测：三项叠加，让「设定目标 zoom → 第一块瓦片落下」之间出现 8.38 秒纯等待
//   （点击滑块到 z10 那轮，总耗时 9.83s，而 6 块瓦片下载本身只要 1.37s）。
//   这三项是纯人造延迟，按实测下调（原 250/800/400）。
#define FETCH_DEBOUNCE_MS 80
#define FETCH_MIN_MS      300
#define FETCH_SETTLE_MS   150   // 拖动中持续移动时，停手/停顿超过此时间才拉目标级瓦片（避免拉一堆中间级）

// 瓦片主机：每轮拉图开始前显式解析一次 IPv4 并复用，省掉「每块瓦片一次」的 DNS 往返
// （6 块就是 6 次；数字字面量走 lwIP 的 ipaddr_aton 快路径，不再查 DNS）。解析失败则回退整串 URL。
#define MAP_TILE_HOST "wprd01.is.autonavi.com"

// 缺失瓦片 / 屏幕底色（深蓝灰，避免“黑屏”歧义）
#define TILE_BG_RGB565 ((uint16_t)(((18 >> 3) << 11) | ((22 >> 2) << 5) | (30 >> 3)))

// ===================== 状态 =====================
extern lv_obj_t* ui_Screen5;               // SquareLine 生成的导航屏：地图直接渲染到这里
extern lv_obj_t* ui_ImgButton11;           // SquareLine 生成的“返回”图片按钮（其事件切回 ui_Screen2）
extern lv_obj_t* ui_Slider1;               // SquareLine 生成的缩放滑块：位置直接映射 zoom（中间=默认级别，右拖放大/左拖缩小，停在哪即当前级别）
static lv_obj_t* g_mapImg    = nullptr;   // 合成后的视口底图
static lv_obj_t* g_devDot    = nullptr;   // 自身定位标记（画布绘制的水滴图标，内写“我”）
static uint8_t*  g_devBuf    = nullptr;   // 水滴图标画布缓冲（RGBA，常驻不释放）
static lv_obj_t* g_destDot   = nullptr;   // 目标标记（画布绘制的水滴图标，内写“救”，红）
static uint8_t*  g_destBuf   = nullptr;   // 目标标记画布缓冲（RGBA，常驻不释放）
static lv_obj_t* g_routeLine = nullptr;   // 矢量路线
static lv_obj_t* g_statusLbl = nullptr;

static bool   g_screenActive = false;     // 当前是否在 Screen5（地图屏）上
static bool   g_mapBuilt    = false;     // 地图 LVGL 对象是否已建到 ui_Screen5（懒构建，首次进屏时建一次）
static double g_centerLat = 0, g_centerLng = 0;  // 地图中心（GCJ-02）
static int    g_zoom = ZOOM_DEF;          // 目标整数 zoom（滑块/捏合驱动，可能尚未渲染）
static int    g_zoomDisp = ZOOM_DEF;      // 已渲染（瓦片就绪）的 zoom：底图合成与叠加层都以此为准
static uint32_t g_lastSliderMove = 0;     // 最近一次滑块/捏合改变 zoom 的时间（去抖，避免拖动中频繁拉图）
static bool   g_hasCenter = false;

static bool   g_viewDirty   = false;     // 视图变化，需重合成（廉价，用缓存）
static bool   g_fetchPending = false;    // 需要（重新）拉取缺失瓦片
static volatile bool g_fetchReq = false;  // core1 置位 → core0 的 map_task 真正拉图
static uint32_t g_lastFetchReq = 0;
static uint32_t g_lastFetchDone = 0;
static bool   g_fetching = false;
// === 异步合成：把 compose_map 的 ~2MB 像素拷贝移到 core0 做，不阻塞 UI 线程 ===
static volatile bool g_composeReq  = false; // core1 置位 → core0 合成 viewBuf（后台缓冲）
static uint32_t g_lastZoomXform = 0;  // 上次做缩放相关处理的时间（节流防卡死，预留）
#define ZOOM_XFORM_MIN_MS 200  // 变换预览最小间隔：低于此值不重复设 zoom，给 LVGL 留渲染时间
static bool   g_loadFailed = false;
static int    g_retryCnt = 0;       // 失败瓦片重试计数（视图变化时清零）

// 手势状态
static int     g_gestMode = 0;            // 0 无 / 1 平移 / 2 捏合
static int16_t g_lastX = 0, g_lastY = 0;
static float   g_lastDist = 0;
// 滑块缩放（ui_Slider1）：滑块位置直接映射 zoom；中间=默认级别，右拖放大/左拖缩小，松手不回弹。
// 拖动时滑块位置即 zoom；非拖动时滑块同步反映（定位/捏合造成的）zoom 变化。
static lv_obj_t* g_zoomSlider = nullptr;  // = ui_Slider1（SquareLine 生成）
static lv_obj_t* g_locateBtn  = nullptr;  // “定位”按钮句柄（用于触摸避让）
static lv_obj_t* g_delBtn     = nullptr;  // “删除”按钮：取消网页下发的导航任务（位于定位按钮上方）
static lv_obj_t* g_confirmBox = nullptr;  // 删除确认弹窗（模态，初始隐藏）
static lv_obj_t* g_confirmYes = nullptr;  // 弹窗“确认”按钮
static lv_obj_t* g_confirmNo  = nullptr;  // 弹窗“取消”按钮
static lv_obj_t* g_confirmLbl = nullptr;  // 弹窗提示文字
static bool      g_confirmOpen = false;   // 确认弹窗是否打开（用于触摸避让）
static int      g_sliderMin = 0, g_sliderMax = 100;  // 滑块量程（build 时缓存）
static bool     g_sliderDragging = false; // 手指是否正按在滑块上拖动
static bool     g_sliderInit     = false; // 缩放滑块事件是否已挂（屏重建后需按“是否同一对象”重挂，避免重复）

// 视口合成缓冲（PSRAM，MAP_W×MAP_H RGB565）：双缓冲 ping-pong，消除 core0 写 / core1 显示读 的无锁并发撕裂与崩溃。
//   g_viewBufFront = 当前 LVGL 正在显示的缓冲（core1 只读）；core0 合成到 g_viewBufBack，完成后加锁交换指针。
static uint16_t* g_viewBufFront = nullptr;
static uint16_t* g_viewBufBack  = nullptr;
static SemaphoreHandle_t g_viewMut = nullptr;  // 保护“前台指针交换 + compose 与显示间的临界区”
static bool   g_viewSwapped = false;           // core0 合成完并交换指针后置位，core1 据此刷新显示
static lv_img_dsc_t g_dsc;

// 瓦片缓存
struct TileSlot {
    int32_t  x, y;        // 已回绕的 x、原始 y（y 可能越界，越界视为缺失）
    int      z;
    bool     valid;
    bool     busy;        // 正在解码，合成时跳过避免读到半成品
    uint32_t stamp;       // 最近一次命中/写入的序号 → LRU 淘汰依据
    uint16_t* buf;        // TILE_SIZE×TILE_SIZE RGB565（PSRAM）
};
static TileSlot g_tiles[TILE_CACHE_N];
static uint32_t g_useSeq = 0;   // 使用序号自增源（LRU）

// 可视区几何：★ 必须是【值类型】，不能是全局共享变量。
// 2026-10-13 实测血案：compute_view 被 core0(map_task, z=g_zoom)、core0(compose_viewbuf, z=g_zoomDisp)、
//   core1(all_tiles_ready, z=g_zoom) 三处调用；若写全局，两核会互相覆盖 →
//   ① 拉图轮里出现 `tile 105,55 z6`（z6 合法 x 最大 63）→ 服务器回 179 字节错误瓦片；
//   ② 切档判据失真（日志里 `zoom snapped -> 7` 早于 z7 瓦片真正到位）。
//   改为「纯函数 + 出参」后，跨核竞态从根上消失，且不引入任何锁（绝不阻塞网络 I/O）。
struct MapGeom {
    int32_t cols, rows;
    int32_t startTileX, startTileY;
    int16_t startOffX, startOffY;
    int32_t worldW;
};

// 矢量路线点缓冲
static lv_point_t* g_linePts = NULL;   // ★2026-10-14k 改 PSRAM 动态分配（1.6KB 内部 DRAM ⇒ PSRAM），map_view_init 里分配
static bool   g_overlayDirty = true;      // 需重画自身/目标/路线叠加
// ★ 2026-10-20：首次定位自动归位用的两个状态
static bool   s_fixCentered = false;      // 是否已经为"第一次拿到定位"做过镜头归位（只做一次）
static bool   s_userMoved   = false;      // 用户是否自己拖过地图/按过"定位"（做过就不再自动干预）

// ===================== 瓦片数学 =====================
static double lon2tile(double lon, int z) { return (lon + 180.0) / 360.0 * (double)(1 << z); }
static double lat2tile(double lat, int z)
{
    double latRad = lat * M_PI / 180.0;
    return (1.0 - log(tan(latRad) + 1.0 / cos(latRad)) / M_PI) / 2.0 * (double)(1 << z);
}

// 依据中心(经纬度, GCJ-02)与整数 zoom 计算可视区所需瓦片几何。
// ★ 纯函数：结果写进出参 out，绝不碰任何全局 —— 见上面 MapGeom 的跨核竞态说明。
static void compute_view(double lat, double lng, int z, MapGeom* out)
{
    out->worldW = (int32_t)(1 << z);
    double fx = lon2tile(lng, z);
    double fy = lat2tile(lat, z);
    int32_t tx = (int32_t)floor(fx);
    int32_t ty = (int32_t)floor(fy);
    double fracX = fx - (double)tx;
    double fracY = fy - (double)ty;
    int16_t tOffX = (int16_t)(fracX * TILE_SIZE);
    int16_t tOffY = (int16_t)(fracY * TILE_SIZE);
    int16_t offX = (int16_t)(MAP_W / 2 - tOffX);
    int16_t offY = (int16_t)(MAP_H / 2 - tOffY);

    float cL = (float)offX / TILE_SIZE;
    float cR = (float)(MAP_W - (offX + TILE_SIZE)) / TILE_SIZE;
    out->cols = (int32_t)(ceil(cL) + 1 + ceil(cR));
    int16_t sOffX = (int16_t)(offX - (int16_t)(ceil(cL) * TILE_SIZE));

    float rT = (float)offY / TILE_SIZE;
    float rB = (float)(MAP_H - (offY + TILE_SIZE)) / TILE_SIZE;
    out->rows = (int32_t)(ceil(rT) + 1 + ceil(rB));
    int16_t sOffY = (int16_t)(offY - (int16_t)(ceil(rT) * TILE_SIZE));

    out->startTileX = tx - (int32_t)ceil(cL);
    out->startTileY = ty - (int32_t)ceil(rT);
    out->startOffX  = sOffX;
    out->startOffY  = sOffY;
}

// 网格(gx,gy) → 实际瓦片坐标与绘制偏移（几何全部来自调用方自己的 g）
static void grid_to_tile(const MapGeom* g, int gx, int gy,
                         int32_t* outX, int32_t* outY, int* drawX, int* drawY)
{
    int32_t tx = ((g->startTileX + gx) % g->worldW + g->worldW) % g->worldW;  // 经度回绕
    int32_t ty = g->startTileY + gy;
    *outX = tx; *outY = ty;
    *drawX = g->startOffX + gx * TILE_SIZE;
    *drawY = g->startOffY + gy * TILE_SIZE;
}

static TileSlot* find_tile(int32_t x, int32_t y, int z)
{
    for (int i = 0; i < TILE_CACHE_N; i++)
        if (g_tiles[i].valid && g_tiles[i].x == x && g_tiles[i].y == y && g_tiles[i].z == z) {
            g_tiles[i].stamp = ++g_useSeq;   // 命中即刷新 LRU 时间戳
            return &g_tiles[i];
        }
    return nullptr;
}

static TileSlot* alloc_slot(void)
{
    // 1) 优先用空槽
    for (int i = 0; i < TILE_CACHE_N; i++)
        if (!g_tiles[i].valid && !g_tiles[i].busy) return &g_tiles[i];
    // 2) 全占用 → 淘汰「最久未使用」的槽（原来是无脑轮转 g_evictIdx，会把刚看过的那级整片踢掉）
    int victim = -1;
    uint32_t oldest = 0xFFFFFFFFu;
    for (int i = 0; i < TILE_CACHE_N; i++) {
        if (g_tiles[i].busy) continue;              // 正在解码的不能动
        if (g_tiles[i].stamp < oldest) { oldest = g_tiles[i].stamp; victim = i; }
    }
    if (victim < 0) victim = 0;                     // 理论上到不了（busy 槽极少且短暂）
    TileSlot* s = &g_tiles[victim];
    s->valid = false; s->busy = false;
    return s;
}

// ===================== core0：拉取并解码单块瓦片 =====================
// ★ 2026-10-13 血案（务必勿再犯）：曾为省一次 DNS 往返，改为「先解析 IP，再 IP 直连」
//   `http.begin(client, hostIp, 80, path)` —— 结果 HTTPClient 发出的是 `Host: <IP>`，
//   而高德瓦片 CDN 校验 Host 必须为域名 → 245 次请求 100% 返回 403，地图完全加载不出来。
//   已回退为整串域名 URL（Host 头即域名）。DNS 那点开销远不值得冒这个险。
static bool fetch_tile(int32_t x, int32_t y, int z, uint16_t* outRGB565)
{
    if (!outRGB565) return false;   // PSRAM 分配失败时安全跳过，不写空指针
    // ★ 进地图屏时 WiFi 往往还没连上（启动后约 9s 才就绪）：未连网时 DNS 必然失败，
    //   这里提前拦截，避免首屏狂刷 "DNS Failed" 并浪费重试计数（根因：地图进屏早于 WiFi 就绪）。
    if (WiFi.status() != WL_CONNECTED) {
        return false;
    }
    char url[200];
    snprintf(url, sizeof(url),
             "http://" MAP_TILE_HOST "/appmaptile?lang=zh_cn&size=1&style=7&x=%ld&y=%ld&z=%d&ppt=1",
             (long)x, (long)y, z);

    bool ok = false;
    if (!g_netMutex) { Serial.println("[MAP] netMutex NULL, skip tile"); return false; }
    // ★ 2026-10-13 实测修正：曾把超时 8000→1500ms（想省"白等 8 秒"），结果 180s 内
    //   `mutex timeout` 由 7 次暴涨到 171 次、地图零成功 —— 持锁方（天气/遥测等公网 HTTPS，
    //   目标当前不可达）单次持锁就有 3~8 秒，1.5 秒几乎永远抢不到。恢复 8000ms。
    if (xSemaphoreTake(g_netMutex, pdMS_TO_TICKS(8000)) != pdTRUE) {
        Serial.println("[MAP] mutex timeout, skip tile"); return false;
    }
    {
        WiFiClient client;          // 明文 HTTP，无需 WiFiClientSecure（避开 SSL 内存尖峰）
        client.setTimeout(6000);    // 底层读写/连接整体上限，防止偶发卡死把 g_fetching 顶死
        HTTPClient http;
        http.setConnectTimeout(2500);
        http.setTimeout(6000);
        bool began = http.begin(client, url);   // ★ 必须用完整域名 URL，见函数头血案说明
        if (began) {
            int code = http.GET();
            if (code == HTTP_CODE_OK) {
                // ★ 关键：绝不拿 getString() 取二进制 PNG（会截断/错乱）。
                //   按 Content-Length 直接从流 readBytes 到 PSRAM（二进制安全）。
                int contentLen = http.getSize();
                WiFiClient* stream = http.getStreamPtr();
                int cap = (contentLen > 0) ? contentLen : 40000;
                if (cap > 0 && cap <= 200000 && stream) {
                    uint8_t* buf = (uint8_t*)heap_caps_malloc(cap, MALLOC_CAP_SPIRAM);
                    if (buf) {
                        int total = 0;
                        uint32_t t0 = millis();
                        uint32_t lastData = t0;
                        while (total < cap) {
                            int avail = stream->available();
                            if (avail > 0) {
                                size_t want = (size_t)(cap - total);
                                if ((size_t)avail < want) want = (size_t)avail;
                                int r = stream->readBytes(buf + total, want);
                                if (r <= 0) break;
                                total += r; lastData = millis();
                                if (total >= cap) break;
                            } else {
                                // 收到过数据但 2.5s 无新数据 → 认为传输结束（避免 chunked 时长达 12s 空等）
                                if (total > 0 && millis() - lastData > 2500) break;
                                if (millis() - t0 > 8000) break;   // 总超时 8s（与看门狗 25s 配合，避免永久卡死）
                                delay(2);
                            }
                        }
                        if (total > 100) {
                            Serial.printf("[MAP] tile %ld,%ld z%d bytes=%d\n", (long)x, (long)y, z, total);
                            unsigned char* rgba = nullptr;
                            unsigned w = 0, h = 0;
                            // lodepng 内部分配已强制 PSRAM（见文件头）
                            unsigned err = lodepng_decode32(&rgba, &w, &h, buf, (size_t)total);
                            if (err == 0 && w == TILE_SIZE && h == TILE_SIZE) {
                                for (unsigned i = 0; i < (unsigned)(TILE_SIZE * TILE_SIZE); i++) {
                                    unsigned char* c = rgba + i * 4;
                                    outRGB565[i] = (uint16_t)(((c[0] >> 3) << 11) |
                                                             ((c[1] >> 2) << 5) |
                                                              (c[2] >> 3));
                                }
                                ok = true;
                            } else {
                                Serial.printf("[MAP] tile decode err=%u w=%u h=%u\n", err, w, h);
                            }
                            if (rgba) free(rgba);
                        } else {
                            Serial.printf("[MAP] tile %ld,%ld short total=%d\n", (long)x, (long)y, total);
                        }
                        free(buf);
                    } else {
                        Serial.println("[MAP] tile malloc fail");
                    }
                } else {
                    Serial.printf("[MAP] tile bad cap=%d\n", cap);
                }
            } else {
                Serial.printf("[MAP] tile http=%d x=%ld y=%ld z=%d\n", code, (long)x, (long)y, z);
            }
            http.end();
        } else {
            Serial.println("[MAP] tile begin fail");
        }
        client.stop();   // ★ 强制回收 socket（与 asr_upload 同源 fd 泄漏坑），长期运行不堆积
    }
    xSemaphoreGive(g_netMutex);
    return ok;
}

// ===================== core0：批量补齐可视区缺失瓦片 =====================
static void compose_viewbuf(void);  // 前向声明（map_task 调用，定义在下方）
static void map_task(void* arg)
{
    (void)arg;
    for (;;) {
        if (g_fetchReq && g_screenActive) {
            g_fetchReq = false;
            g_fetching = true;
            g_lastFetchReq = millis();

            // 快照当前视图，避免循环途中被 core1 改写
            double lat = g_centerLat, lng = g_centerLng;
            int z = g_zoom;
            // ★ 几何全部装在【本地值】里（不再写全局）→ 从根上消除与 core1 的跨核竞态
            MapGeom g;
            compute_view(lat, lng, z, &g);

            // ★ 瓦片按「离屏幕中心由近及远」的顺序拉取。
            //   原来是 for(gy){for(gx)} —— 从【左上角】开始，而视线在屏幕中心，
            //   中心块反而是最后一个到位，用户只能干等。格数 ≤9，插入排序足够。
            int order[64]; int orderN = 0;
            for (int gy = 0; gy < g.rows; gy++)
                for (int gx = 0; gx < g.cols; gx++)
                    if (orderN < (int)(sizeof(order) / sizeof(order[0]))) order[orderN++] = gy * g.cols + gx;
            {
                const int ccx = g.cols / 2, ccy = g.rows / 2;
                for (int i = 1; i < orderN; i++) {
                    int v = order[i];
                    int dx = (v % g.cols) - ccx, dy = (v / g.cols) - ccy;
                    int key = dx * dx + dy * dy;
                    int j = i - 1;
                    while (j >= 0) {
                        int u = order[j];
                        int ux = (u % g.cols) - ccx, uy = (u / g.cols) - ccy;
                        if (ux * ux + uy * uy <= key) break;
                        order[j + 1] = order[j]; j--;
                    }
                    order[j + 1] = v;
                }
            }

            bool anyFail = false;
            int  fetched = 0;
            for (int i = 0; i < orderN; i++) {
                int gx = order[i] % g.cols, gy = order[i] / g.cols;
                int32_t tx, ty; int dx, dy;
                grid_to_tile(&g, gx, gy, &tx, &ty, &dx, &dy);
                if (ty < 0 || ty >= g.worldW) continue;       // 越界纬度 → 缺失
                if (find_tile(tx, ty, z)) continue;            // 已缓存 → 跳过
                TileSlot* s = alloc_slot();
                s->busy = true; s->valid = false;
                bool ok = fetch_tile(tx, ty, z, s->buf);
                if (ok) {
                    s->x = tx; s->y = ty; s->z = z; s->valid = true; s->busy = false;
                    s->stamp = ++g_useSeq;                     // 记录使用序号（LRU）
                    fetched++;
                } else {
                    s->busy = false; s->valid = false; anyFail = true;
                }
            }
            g_lastFetchDone = millis();
            g_fetching = false;
            if (fetched > 0) {
                g_viewDirty = true;   // 新瓦片就绪，触发 core1 立刻重合成
            }
            if (anyFail) {
                // 部分瓦片失败：持续重试（不放弃），网络恢复即逐块浮现；
                // 配合 FETCH_MIN_MS 节流，不会刷爆服务器；看门狗防止偶发卡死把 g_fetching 顶死。
                g_fetchPending = true;
                g_retryCnt++;
                if (g_retryCnt == 1) Serial.println("[MAP] 有瓦片失败，将持续重试...");
            } else {
                g_loadFailed = false; g_retryCnt = 0;
            }
            Serial.printf("[MAP] fetch done fetched=%d fail=%d retry=%d\n", fetched, anyFail, g_retryCnt);
        }
        // === 异步合成：core1 标记 g_composeReq，这里在 core0 合成到后台缓冲；
        //    compose_viewbuf 内部完成后加锁把后台提升为前台并置 g_viewSwapped，core1 据此刷新显示 ===
        if (g_composeReq && g_screenActive) {
            g_composeReq = false;
            compose_viewbuf();   // 内含双缓冲交换 + g_viewSwapped 置位
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}

// ===================== core1：合成视口（仅拷贝缓存瓦片，写到指定 dst 缓冲） =====================
static void blit_tile_to(const TileSlot* s, int drawX, int drawY, uint16_t* dst)
{
    if (!s || !s->buf || !dst) return;
    // 完全离屏（右/下边缘在视口左侧/上方之外）直接跳过：
    // 否则 drawX+TILE_SIZE<=0 会让下面 dx1 取负值，memcpy 长度 (size_t)(负) 变成约 40 亿，
    // 越界狂写 PSRAM、踩烂 LVGL 内存池（表现为 lv_label_set_text 释放时 PANIC / 地图黑屏）。
    if (drawX + TILE_SIZE <= 0 || drawY + TILE_SIZE <= 0) return;
    int dx0 = (drawX < 0) ? 0 : drawX;
    int dy0 = (drawY < 0) ? 0 : drawY;
    int dx1 = drawX + TILE_SIZE;
    int dy1 = drawY + TILE_SIZE;
    if (dx1 > MAP_W) dx1 = MAP_W;      // 钳到右边界
    if (dy1 > MAP_H) dy1 = MAP_H;      // 钳到下边界
    if (dx1 <= dx0 || dy1 <= dy0) return;   // 钳制后仍无有效区域
    int sx0 = (drawX < 0) ? -drawX : 0;
    int sy0 = (drawY < 0) ? -drawY : 0;
    for (int dy = dy0; dy < dy1; dy++) {
        int sy = sy0 + (dy - dy0);
        const uint16_t* src = s->buf + sy * TILE_SIZE + sx0;
        uint16_t* d = dst + (size_t)dy * MAP_W + dx0;
        memcpy(d, src, (size_t)(dx1 - dx0) * 2);
    }
}

static void fill_dark_to(uint16_t* dst, int drawX, int drawY)
{
    if (!dst) return;
    if (drawX + TILE_SIZE <= 0 || drawY + TILE_SIZE <= 0) return;  // 完全离屏：跳过
    int dx0 = (drawX < 0) ? 0 : drawX;
    int dy0 = (drawY < 0) ? 0 : drawY;
    int dx1 = drawX + TILE_SIZE;
    int dy1 = drawY + TILE_SIZE;
    if (dx1 > MAP_W) dx1 = MAP_W;
    if (dy1 > MAP_H) dy1 = MAP_H;
    if (dx1 <= dx0 || dy1 <= dy0) return;
    for (int dy = dy0; dy < dy1; dy++) {
        uint16_t* d = dst + (size_t)dy * MAP_W + dx0;
        for (int dx = dx0; dx < dx1; dx++) *d++ = TILE_BG_RGB565;
    }
}

// core0 合成：把缓存瓦片拷贝到“后台缓冲” g_viewBufBack（不碰 LVGL、不碰前台缓冲，可在后台任务做）
static void compose_viewbuf(void)
{
    if (!g_viewBufBack) return;   // PSRAM 未就绪时跳过合成，避免空指针
    if (!g_mapImg)  return;       // 地图对象尚未建到 ui_Screen5（懒构建前）时不合成，避免空指针
    uint16_t* dst = g_viewBufBack;
    MapGeom g;                                   // 本地几何（见 MapGeom 说明：不可用共享全局）
    compute_view(g_centerLat, g_centerLng, g_zoomDisp, &g);
    for (int gy = 0; gy < g.rows; gy++) {
        for (int gx = 0; gx < g.cols; gx++) {
            int32_t tx, ty; int dx, dy;
            grid_to_tile(&g, gx, gy, &tx, &ty, &dx, &dy);
            if (ty < 0 || ty >= g.worldW) { fill_dark_to(dst, dx, dy); continue; }
            TileSlot* s = find_tile(tx, ty, g_zoomDisp);
            if (s && s->valid && !s->busy) blit_tile_to(s, dx, dy, dst);
            else fill_dark_to(dst, dx, dy);
        }
    }
    // 合成完成：加锁把后台缓冲提升为前台（LVGL 显示），旧前台变新后台（下次覆盖写，无需清零）
    if (g_viewMut && xSemaphoreTake(g_viewMut, pdMS_TO_TICKS(50)) == pdTRUE) {
        uint16_t* tmp = g_viewBufFront;
        g_viewBufFront = g_viewBufBack;
        g_viewBufBack  = tmp;
        g_dsc.data = (const uint8_t*)g_viewBufFront;
        xSemaphoreGive(g_viewMut);
        g_viewSwapped = true;   // 通知 core1：有新图可显示
    }
}

// ===================== 坐标换算（叠加层） =====================
static double meters_per_pixel(void)
{
    double latRad = g_centerLat * M_PI / 180.0;
    return 156543.03392 * cos(latRad) / (double)(1 << g_zoomDisp);
}

// GCJ-02 坐标 → 屏幕像素（地图以 g_centerLat/Lng 为中心）
static void geo_to_px(double lat, double lng, int* px, int* py)
{
    double latRad = g_centerLat * M_PI / 180.0;
    double dxm = (lng - g_centerLng) * 111320.0 * cos(latRad);
    double dym = (lat - g_centerLat) * 110540.0;
    double mpp = meters_per_pixel();
    *px = (int)(MAP_W / 2 + dxm / mpp);
    *py = (int)(MAP_H / 2 - dym / mpp);
}

// 像素平移 → 调整地图中心（拖动方向与内容移动一致）
static void pan_by_px(int dxPx, int dyPx)
{
    double latRad = g_centerLat * M_PI / 180.0;
    double mpp = meters_per_pixel();
    double dxm = dxPx * mpp;
    double dym = dyPx * mpp;
    g_centerLng -= dxm / (111320.0 * cos(latRad));
    g_centerLat += dym / 110540.0;
    g_hasCenter = true;
    s_userMoved = true;       // 用户亲手拖过：之后不再自动把镜头拽回"我"
    g_overlayDirty = true;
    g_viewDirty = true;       // 立即用缓存重合成（顺滑）
    g_fetchPending = true;    // 异步补齐新暴露瓦片
    g_retryCnt = 0;           // 视图已变，重置失败重试计数
}

// ===================== 叠加层刷新 =====================
static void refresh_overlays(void)
{
    // 自身定位标记（水滴图标，尖端指向“我”的 GCJ-02 位置；不用侧边文字标注，已在图标上写“我”）
    double selfLat = 0, selfLng = 0;
    bool haveSelf = false;
    if (g_gps_fix) {
        wgs84_to_gcj02(g_gps_lat, g_gps_lng, &selfLat, &selfLng);
        haveSelf = true;
    }
    if (haveSelf) {
        int x, y;
        geo_to_px(selfLat, selfLng, &x, &y);
        lv_obj_clear_flag(g_devDot, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_pos(g_devDot, x - DEV_TIP_X, y - DEV_TIP_Y);  // 让水滴尖端落在定位点
    } else {
        lv_obj_add_flag(g_devDot, LV_OBJ_FLAG_HIDDEN);
    }

    // 目标（水滴图标“救”，尖端指向目的地；不在地图上标注地名，直接看地图即可）
    if (g_navActive) {
        double dLat = nav_dest_lat(), dLng = nav_dest_lng();
        if (dLat != 0.0 || dLng != 0.0) {
            int x, y;
            geo_to_px(dLat, dLng, &x, &y);
            lv_obj_clear_flag(g_destDot, LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_pos(g_destDot, x - DEV_TIP_X, y - DEV_TIP_Y);  // 让水滴尖端落在目的地
        } else {
            lv_obj_add_flag(g_destDot, LV_OBJ_FLAG_HIDDEN);
        }
    } else {
        lv_obj_add_flag(g_destDot, LV_OBJ_FLAG_HIDDEN);
    }

    // 矢量路线（仅当视图或路线变化时才重建点）
    if (g_overlayDirty) {
        if (g_routePts && g_linePts && g_routeBBoxValid && g_routePtCount > 0) {
            int n = 0;
            for (int i = 0; i < g_routePtCount && n < NAV_MAX_ROUTE_PTS; i++) {
                int x, y;
                geo_to_px(g_routePts[i].lat, g_routePts[i].lng, &x, &y);
                g_linePts[n].x = x;
                g_linePts[n].y = y;
                n++;
            }
            if (n > 1) {
                lv_line_set_points(g_routeLine, g_linePts, n);
                lv_obj_clear_flag(g_routeLine, LV_OBJ_FLAG_HIDDEN);
            } else {
                lv_obj_add_flag(g_routeLine, LV_OBJ_FLAG_HIDDEN);
            }
        } else {
            lv_obj_add_flag(g_routeLine, LV_OBJ_FLAG_HIDDEN);
        }
        g_overlayDirty = false;
    }

    // 状态文字
    if (g_statusLbl) {
        const char* st;
        if (WiFi.status() != WL_CONNECTED)   st = "等待网络...";
        else if (g_fetching)                 st = "地图加载中...";
        else if (g_retryCnt > 0)             st = "瓦片重试中...";
        else if (!g_gps_fix)                 st = "未定位·全国视图";
        else                                  st = "";
        lv_label_set_text(g_statusLbl, st);
    }
}

// ===================== 手势 =====================
// ---------- 缩放滑块相关辅助 ----------
// 滑块位置 ↔ zoom 幂曲线映射：中间=默认级别，一端=全国(ZOOM_MIN)，另一端=楼栋级(ZOOM_MAX)。
// 用幂曲线而非线性，是为让“拉到底能看到全国”且中段仍可精细控制（低 zoom 跨度大、高 zoom 跨度小）。
static int slider_to_zoom(int v)
{
    if (g_sliderMax <= g_sliderMin) return ZOOM_DEF;
    float t = (float)(v - g_sliderMin) / (g_sliderMax - g_sliderMin);   // 0..1
    if (t < 0) t = 0; else if (t > 1) t = 1;
    float z = ZOOM_MIN + (ZOOM_MAX - ZOOM_MIN) * powf(t, ZOOM_CURVE_K);
    int zi = (int)(z + 0.5f);
    if (zi < ZOOM_MIN) zi = ZOOM_MIN;
    if (zi > ZOOM_MAX) zi = ZOOM_MAX;
    return zi;
}
static int zoom_to_slider(int z)
{
    if (g_sliderMax <= g_sliderMin) return (g_sliderMin + g_sliderMax) / 2;
    if (z < ZOOM_MIN) z = ZOOM_MIN;
    if (z > ZOOM_MAX) z = ZOOM_MAX;
    float t = (float)(z - ZOOM_MIN) / (ZOOM_MAX - ZOOM_MIN);
    float v = g_sliderMin + (g_sliderMax - g_sliderMin) * powf(t, 1.0f / ZOOM_CURVE_K);
    int vi = (int)(v + 0.5f);
    if (vi < g_sliderMin) vi = g_sliderMin;
    if (vi > g_sliderMax) vi = g_sliderMax;
    return vi;
}

// 滑块缩放轮询：拖动时滑块位置即 zoom；非拖动时把滑块同步到当前 zoom（反映定位/捏合变化）
static void poll_slider_zoom(void)
{
    if (!g_zoomSlider) return;
    if (g_sliderDragging) {
        int target = slider_to_zoom(lv_slider_get_value(g_zoomSlider));
        if (target != g_zoom) {
            g_zoom = target;                 // 仅更新“目标 zoom”，不立即重拉瓦片
            g_lastSliderMove = millis();     // 记时间戳，用于去抖（避免拖动中频繁拉图）
            g_fetchPending = true;           // 异步补齐目标 zoom 瓦片（预览阶段用 transform 顶着）
            g_retryCnt = 0;
            Serial.printf("[MAP] slider target -> %d (disp %d)\n", g_zoom, g_zoomDisp);
        }
    } else {
        // 非拖动：滑块跟随当前目标 zoom（带 1 格滞回，避免松手瞬间 1 格抖动）
        int want = zoom_to_slider(g_zoom);
        if (abs(lv_slider_get_value(g_zoomSlider) - want) > 1)
            lv_slider_set_value(g_zoomSlider, want, LV_ANIM_OFF);
    }
}

// 滑块按下：进入拖动态（缩放由 poll 读取滑块位置完成）
static void on_slider_press(lv_event_t* e)
{
    (void)e;
    g_sliderDragging = true;
}
// 滑块松手：仅退出拖动态，不回弹到中间（停在哪就表示当前缩放级别）
static void on_slider_release(lv_event_t* e)
{
    (void)e;
    g_sliderDragging = false;
}

// 触摸是否落在某个控件上（滑块 / 定位按钮 / 返回按钮），落在上面时不平移地图
static bool point_in_obj(lv_obj_t* obj, int16_t x, int16_t y)
{
    if (!obj) return false;
    lv_area_t a; lv_obj_get_coords(obj, &a);
    return (x >= a.x1 && x <= a.x2 && y >= a.y1 && y <= a.y2);
}
static bool touch_on_control(void)
{
    if (g_touchCount == 0) return false;
    // 确认弹窗打开时：任何触摸都视为“在控件上”，屏蔽地图平移/捏合（弹窗需优先响应按钮）
    if (g_confirmOpen && g_confirmBox && !lv_obj_has_flag(g_confirmBox, LV_OBJ_FLAG_HIDDEN)) {
        return true;
    }
    return point_in_obj(g_zoomSlider,    g_touchPts[0].x, g_touchPts[0].y)
        || point_in_obj(g_locateBtn,    g_touchPts[0].x, g_touchPts[0].y)
        || point_in_obj(g_delBtn,       g_touchPts[0].x, g_touchPts[0].y)
        || point_in_obj(ui_ImgButton11, g_touchPts[0].x, g_touchPts[0].y);
}

// 滑块缩放（位置直接映射 zoom，松手不回弹） + 单指平移 + 双指捏合（加分项）
static void handle_gestures(void)
{
    // 1) 滑块缩放：拖动时滑块位置即 zoom；非拖动时滑块同步反映当前 zoom
    poll_slider_zoom();
    // 2) 触摸落在控件（滑块 / 定位 / 返回）上时不平移地图，避免拖动滑块时地图被拖动
    if (touch_on_control()) return;
    // 3) 单指平移
    if (g_touchCount == 1) {
        if (g_gestMode != 1) { g_gestMode = 1; g_lastX = g_touchPts[0].x; g_lastY = g_touchPts[0].y; }
        else {
            int dx = g_touchPts[0].x - g_lastX;
            int dy = g_touchPts[0].y - g_lastY;
            if (dx || dy) { pan_by_px(dx, dy); g_lastX = g_touchPts[0].x; g_lastY = g_touchPts[0].y; }
        }
    } else if (g_touchCount == 2) {
        // 双指捏合（FT6206 仅两指分处屏幕左右两半时有效，作为加分项保留）
        float d = (float)sqrt((double)((g_touchPts[0].x - g_touchPts[1].x) * (g_touchPts[0].x - g_touchPts[1].x)
                                        + (g_touchPts[0].y - g_touchPts[1].y) * (g_touchPts[0].y - g_touchPts[1].y)));
        if (g_gestMode != 2) { g_gestMode = 2; g_lastDist = d; }
        else if (d > 0 && g_lastDist > 0) {
            if (d > g_lastDist * 1.15f && g_zoom < ZOOM_MAX) {
                g_zoom++; g_lastDist = d; g_fetchPending = true; g_lastSliderMove = millis(); g_retryCnt = 0;
                Serial.printf("[MAP] pinch zoom in -> %d\n", g_zoom);
            } else if (d < g_lastDist * 0.87f && g_zoom > ZOOM_MIN) {
                g_zoom--; g_lastDist = d; g_fetchPending = true; g_lastSliderMove = millis(); g_retryCnt = 0;
                Serial.printf("[MAP] pinch zoom out -> %d\n", g_zoom);
            } else {
                g_lastDist = d;
            }
        }
    } else {
        g_gestMode = 0; g_lastDist = 0;
    }
}

// 切档门槛：目标 zoom 的【中心瓦片】已缓存即可切档。
// ★ 原来是 all_tiles_ready()「全有或全无」：差一块就一直用旧图 → 用户看到「静止 → 跳变」；
//   而且只要有一块瓦片失败（失败即整轮重试）就能无限拖住切档。
//   实测 z10 那轮：6 块全下完才切（首块 206.09s，切档 207.54s），其实首块一落地就能给用户看。
//   改为「中心块就绪即切」：compose_viewbuf 对缺失块本来就填深色底（fill_dark_to），
//   呈现效果是「中心先清晰、四周随后逐块浮现」，不会花屏。
static bool center_tile_ready(int z)
{
    if (!g_hasCenter) return false;
    MapGeom g;                                   // 本地几何（见 MapGeom 说明：不可用共享全局）
    compute_view(g_centerLat, g_centerLng, z, &g);
    int32_t tx, ty; int dx, dy;
    grid_to_tile(&g, g.cols / 2, g.rows / 2, &tx, &ty, &dx, &dy);
    if (ty < 0 || ty >= g.worldW) return false;  // 中心落在无瓦片的极区：不切
    return find_tile(tx, ty, z) != nullptr;
}

// 前向声明：map_screen_enter 在下方会调用 build_map_ui
static void build_map_ui(void);

// 判断当前地图 LVGL 对象是否仍挂在“活着”的 ui_Screen5 上。
// SquareLine 在进出屏时会 destroy/重建整屏（ui_Screen5_screen_destroy 把全局指针置 NULL、
// 重新进入再 target_init），若屏被重建，旧的 g_mapImg 等已成为悬空指针，必须重建。
static bool map_objects_valid(void)
{
    if (!g_mapBuilt || !g_mapImg || !ui_Screen5) return false;
    return lv_obj_get_parent(g_mapImg) == (lv_obj_t*)ui_Screen5;
}

// 进入 Screen5（首次或切回）：确保地图对象有效并复位视图状态。
// 这是修复“在 GPS 屏停留较久后切走再切回黑屏”的核心——每次进屏都（重新）构建地图对象、
// 复位缩放变换并强制重绘/重拉，避免旧对象悬空或变换/源状态残留导致的黑屏。
// 在画布上绘制“水滴”定位图标：白边蓝底，中央写“我”
static void draw_dev_marker(void)
{
    if (!g_devDot || !g_devBuf) return;
    lv_canvas_fill_bg(g_devDot, lv_color_black(), LV_OPA_TRANSP);  // 透明底
    // 外圈（白）水滴：尖端在底部中央，鼓包在上
    static const lv_point_t outer[8] = {
        {15,39},{26,18},{24,8},{17,3},{15,2},{13,3},{6,8},{4,18}
    };
    // 内圈（蓝）水滴：相对外圈向心收缩，留出白色描边
    static const lv_point_t inner[8] = {
        {15,32},{24,18},{22,10},{17,6},{15,5},{13,6},{8,10},{6,18}
    };
    lv_draw_rect_dsc_t pd;
    lv_draw_rect_dsc_init(&pd);
    pd.bg_color = lv_color_white();
    pd.bg_opa   = LV_OPA_COVER;
    lv_canvas_draw_polygon(g_devDot, outer, 8, &pd);
    pd.bg_color = lv_color_make(0, 120, 255);
    lv_canvas_draw_polygon(g_devDot, inner, 8, &pd);
    // “我”字（白，落在鼓包中央）
    lv_draw_label_dsc_t td;
    lv_draw_label_dsc_init(&td);
    td.color = lv_color_white();
    td.font  = &ui_font_map;
    lv_canvas_draw_text(g_devDot, 7, 8, DEV_W - 6, &td, "我");
}

// 在画布上绘制“水滴”目标图标：白边红底，中央写“救”（与目标“我”同款造型，便于在地图上直接分辨）
static void draw_dest_marker(void)
{
    if (!g_destDot || !g_destBuf) return;
    lv_canvas_fill_bg(g_destDot, lv_color_black(), LV_OPA_TRANSP);  // 透明底
    static const lv_point_t outer[8] = {
        {15,39},{26,18},{24,8},{17,3},{15,2},{13,3},{6,8},{4,18}
    };
    static const lv_point_t inner[8] = {
        {15,32},{24,18},{22,10},{17,6},{15,5},{13,6},{8,10},{6,18}
    };
    lv_draw_rect_dsc_t pd;
    lv_draw_rect_dsc_init(&pd);
    pd.bg_color = lv_color_white();
    pd.bg_opa   = LV_OPA_COVER;
    lv_canvas_draw_polygon(g_destDot, outer, 8, &pd);
    pd.bg_color = lv_color_make(255, 40, 40);   // 红底
    lv_canvas_draw_polygon(g_destDot, inner, 8, &pd);
    // “救”字（白，落在鼓包中央）
    lv_draw_label_dsc_t td;
    lv_draw_label_dsc_init(&td);
    td.color = lv_color_white();
    td.font  = &ui_font_map;
    lv_canvas_draw_text(g_destDot, 7, 8, DEV_W - 6, &td, "救");
}

// ===== 首次拿到定位后把镜头自动拉到"我"（★ 2026-10-20 新增）=====
// 典型场景：开机立刻进地图屏 —— 这时 GPS 还在搜星，屏幕按"无定位 / 全国视图"打开；
// 1~3 分钟后定位成功，旧逻辑只把"我"的水滴画到真实位置，**镜头仍停在全国视图**，
// 那个点早就落在屏幕外了 ⇒ 用户看到的是"明明定位到了，地图上却什么都没有"。
// 这里在检测到 fix 的第一次，把中心搬到"我"并切到市区档；用户一旦自己拖过地图或按过"定位"就不再插手。
static void maybe_center_on_fix(void)
{
    if (s_fixCentered || s_userMoved || !g_gps_fix) return;
    s_fixCentered = true;
    wgs84_to_gcj02(g_gps_lat, g_gps_lng, &g_centerLat, &g_centerLng);
    g_hasCenter = true;
    g_zoom = ZOOM_DEF;
    g_viewDirty = true; g_overlayDirty = true; g_fetchPending = true; g_retryCnt = 0;
    Serial.printf("[MAP] 首次定位 → 镜头自动归位到\"我\"(%.5f,%.5f) Z%d\n",
                  g_centerLat, g_centerLng, g_zoom);
}

static void map_screen_enter(void)
{
    if (!map_objects_valid()) {
        build_map_ui();          // 屏被重建则旧对象已随屏释放，这里新建；否则 build 内部会先删旧再建
    }
    // 进入 GPS 屏：镜头直接掉到“我”的当前位置；若无定位则以中国地理中心+省级缩放打开
    int enterZoom;
    if (g_gps_fix) {
        wgs84_to_gcj02(g_gps_lat, g_gps_lng, &g_centerLat, &g_centerLng);
        g_hasCenter = true;
        s_fixCentered = true;     // 进屏时已经有定位、已经居中到"我"，不必再触发一次自动归位
        enterZoom = ZOOM_DEF;     // 有定位：市区比例，看清周边
        Serial.printf("[MAP] screen5 enter: 定位到“我”(%.5f,%.5f) Z%d\n", g_centerLat, g_centerLng, enterZoom);
    } else {
        // 无定位：以中国地理中心打开，能看见每个省（不再退回“北京市区”）
        g_centerLat = 35.0; g_centerLng = 105.0; g_hasCenter = true;
        enterZoom = ZOOM_CHINA;   // 省级缩放，各省清晰可见
        Serial.printf("[MAP] screen5 enter: 无定位，打开全国视图(中国中心) Z%d\n", enterZoom);
    }
    g_zoom = enterZoom;
    g_zoomDisp = enterZoom;
    if (g_mapImg) {
        lv_img_set_pivot(g_mapImg, MAP_W / 2, MAP_H / 2);
        lv_img_set_zoom(g_mapImg, 256);          // 复位缩放变换，避免残留导致黑屏/只显示一角
        lv_img_set_src(g_mapImg, &g_dsc);        // 强制重设源，触发重绘
        lv_obj_invalidate(g_mapImg);
    }
    if (g_zoomSlider) lv_slider_set_value(g_zoomSlider, zoom_to_slider(enterZoom), LV_ANIM_OFF);  // 滑块同步
    g_overlayDirty = true;
    g_viewDirty   = true;
    g_fetchPending = true;
    g_retryCnt = 0;
}

// Screen5 进入/离开事件回调：确保每次进出都重建/复位地图（抗 SquareLine 屏重建 + 状态残留）
static void on_screen5_loaded(lv_event_t* e)
{
    (void)e;
    map_screen_enter();
}
static void on_screen5_unloaded(lv_event_t* e)
{
    (void)e;
    // 离开时把地图对象删除并标记失效：屏会被 SquareLine 重建，旧对象随之释放；
    // 下次进入 on_screen5_loaded → map_screen_enter → build_map_ui 重新构建。
    if (g_mapImg)     { lv_obj_del(g_mapImg);     g_mapImg = nullptr; }
    if (g_devDot)     { lv_obj_del(g_devDot);     g_devDot = nullptr; }
    if (g_destDot)    { lv_obj_del(g_destDot);    g_destDot = nullptr; }
    if (g_routeLine)  { lv_obj_del(g_routeLine);  g_routeLine = nullptr; }
    if (g_statusLbl)  { lv_obj_del(g_statusLbl);  g_statusLbl = nullptr; }
    if (g_locateBtn)  { lv_obj_del(g_locateBtn);  g_locateBtn = nullptr; }
    if (g_delBtn)     { lv_obj_del(g_delBtn);     g_delBtn = nullptr; }
    if (g_confirmBox) { lv_obj_del(g_confirmBox); g_confirmBox = nullptr; }  // 含内部子对象
    g_confirmLbl = g_confirmYes = g_confirmNo = nullptr;
    g_confirmOpen = false;
    // 缩放滑块(ui_Slider1) 属 SquareLine，保留；其事件在 build_map_ui 里按“是否同一对象”决定是否重挂
    g_mapBuilt = false;
    g_sliderDragging = false;
    Serial.println("[MAP] screen5 unloaded (map objects released)");
}

// ===================== 每帧刷新（core1 / loop） =====================
void map_view_refresh(void)
{
    // 地图直接渲染在 ui_Screen5：用“当前活动屏是否为 Screen5”判断是否在地图上
    bool active = (lv_scr_act() == ui_Screen5);
    if (active && !g_screenActive) {
        // 首次/切回 Screen5：重建并复位地图（SCREEN_LOADED 回调也会调 map_screen_enter，
        // 这里作兜底，确保对象有效、缩放变换复位、强制重绘重拉，根治“切走再切回黑屏”）。
        map_screen_enter();
    } else if (!active && g_screenActive) {
        Serial.println("[MAP] screen5 inactive");
    }
    g_screenActive = active;
    if (!g_screenActive) return;

    // 1) 手势：单指平移 / 双指捏合 / 滑块缩放（仅更新目标 zoom）
    handle_gestures();

    // 1.5) 首次拿到定位：把镜头从"全国视图"拽到"我"（详见 maybe_center_on_fix 注释）
    maybe_center_on_fix();

    // 2) 缩放处理（去重采样，根治缩放卡顿+崩溃）：
    //    不再对 LVGL 整屏底图做 lv_img_set_zoom 实时重采样（无 GPU，逐帧百万级采样 → 卡 + 并发撕裂崩溃）。
    //    拖动滑块/捏合时只更新目标 g_zoom（map_screen_enter 的切档逻辑在瓦片就绪后才合成对应 zoom 的静态底图）。
    //    缩放过渡用“底图直接跳变/淡入”呈现（离散档语义），core1 显示侧始终保持 zoom=256 只画一张静态图。
    //    因此本步不再调用任何 lv_img_set_zoom，仅确保显示变换恒为 1:1（防御性复位，避免残留）。
    if (g_mapImg) {
        lv_img_set_zoom(g_mapImg, 256);
    }

    // 3) 切档：目标 zoom 的中心瓦片就绪 → 正式切换到该 zoom（合成对应 zoom 静态底图，显示侧恒 1:1）
    //    门槛由「全部瓦片就绪」放宽为「中心瓦片就绪」，四周后续逐块浮现（见 center_tile_ready 说明）
    if (g_zoom != g_zoomDisp && center_tile_ready(g_zoom)) {
        g_zoomDisp = g_zoom;
        g_viewDirty = true;     // 触发 core0 重合成（已切到新 zoomDisp）
        g_overlayDirty = true;
        Serial.printf("[MAP] zoom snapped -> %d\n", g_zoomDisp);
    }

    // 4) 显示刷新（双缓冲，加锁防撕裂）：
    //    core0 合成完会置 g_viewSwapped 并在锁内把 g_dsc.data 指向新前台缓冲；
    //    core1 这里只在“有新图 + 节流间隔”时加锁刷一次 lv_img_set_src（LVGL API 须在 core1 调用）。
    static uint32_t s_lastRedraw = 0;
    if (g_viewDirty) {          // 视图变化 → 请求 core0 重合成后台缓冲
        g_viewDirty = false;
        g_composeReq = true;
    }
    if (g_viewSwapped) {
        g_viewSwapped = false;
        uint32_t nr = millis();
        if (nr - s_lastRedraw >= 60) {           // 最小重绘间隔 60ms，合并多帧手势
            if (g_viewMut && xSemaphoreTake(g_viewMut, pdMS_TO_TICKS(30)) == pdTRUE) {
                if (g_mapImg) lv_img_set_src(g_mapImg, &g_dsc);  // 触发整屏重绘（zoom 恒 256，无重采样）
                xSemaphoreGive(g_viewMut);
                s_lastRedraw = nr;
            }
        }
    }

    // 5) 看门狗：拉图偶发卡死（fetch_tile 阻塞）超过 25s 时强制复位 g_fetching，
    //    避免永久“地图加载中”+ 黑块（真卡死时 map_task 下次空闲会自动继续重试）。
    uint32_t now = millis();
    if (g_fetching && (now - g_lastFetchReq) > 25000) {
        Serial.println("[MAP] fetch watchdog timeout, force reset g_fetching");
        g_fetching = false;
        g_fetchPending = true;
    }
    // 6) 触发拉图（去抖 + 最小间隔；拖动中持续移动则延后到停手/停顿再拉，避免拉一堆中间级）
    //    ★ WiFi 未就绪时不触发拉取（首屏地图进屏早于 WiFi 连上）：保持 g_fetchPending，
    //      等 WiFi 连上后下一帧自然继续，避免无网时反复调 fetch_tile 刷 DNS 失败。
    if (g_fetchPending && !g_fetching && (WiFi.status() == WL_CONNECTED)
        && (now - g_lastSliderMove > FETCH_SETTLE_MS)
        && (now - g_lastFetchReq > FETCH_DEBOUNCE_MS)
        && (now - g_lastFetchDone > FETCH_MIN_MS)) {
        g_fetchPending = false;
        g_fetchReq = true;   // map_task(core0) 真正拉取
    }

    // 7) 叠加层
    refresh_overlays();
}

// ===================== 按钮回调 =====================
// “定位”按钮：把视野直接拉回到当前 GPS 所在处（GCJ-02 中心）
static void on_locate(lv_event_t* e)
{
    (void)e;
    if (g_gps_fix) {
        wgs84_to_gcj02(g_gps_lat, g_gps_lng, &g_centerLat, &g_centerLng);
        g_hasCenter = true;
        s_userMoved = true;       // 用户主动点了"定位"：以后不再自动拽镜头
        g_overlayDirty = true; g_viewDirty = true; g_fetchPending = true; g_retryCnt = 0;
        Serial.println("[MAP] locate -> recenter on GPS");
    } else {
        Serial.println("[MAP] locate ignored: no GPS fix");
    }
}

// “删除”按钮：取消网页下发的导航任务（目标地点 + 路线），只保留自身定位标记。
// 点击先弹确认框，确认后才真正 navigation_cancel()，避免误触。
static void on_delete_click(lv_event_t* e)
{
    (void)e;
    if (g_confirmOpen) return;                 // 已打开则忽略重复点击
    // 弹窗文案：有任务才提示删除确认；无任务则提示无需删除
    const char* tip = g_navActive ? "确认删除该导航任务？\n删除后将不再导航至目标地点" : "当前没有导航任务可删除";
    if (g_confirmLbl) lv_label_set_text(g_confirmLbl, tip);
    if (g_confirmBox) {
        lv_obj_clear_flag(g_confirmBox, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(g_confirmBox);  // 置于最前，盖住地图与按钮
    }
    g_confirmOpen = true;
    Serial.println("[MAP] delete clicked -> open confirm dialog");
}

// 确认框“确认”：真正取消导航任务（清目标/路线/图标，只留自身定位）
static void on_confirm_yes(lv_event_t* e)
{
    (void)e;
    if (g_navActive) {
        navigation_cancel();
        g_overlayDirty = true;   // 立即重画叠加层（隐藏目标与路线）
        Serial.println("[MAP] confirm YES -> navigation_cancel() done");
    } else {
        Serial.println("[MAP] confirm YES -> no active nav, nothing to cancel");
    }
    if (g_confirmBox) lv_obj_add_flag(g_confirmBox, LV_OBJ_FLAG_HIDDEN);
    g_confirmOpen = false;
}

// 确认框“取消”：仅关闭弹窗，不删任务
static void on_confirm_no(lv_event_t* e)
{
    (void)e;
    if (g_confirmBox) lv_obj_add_flag(g_confirmBox, LV_OBJ_FLAG_HIDDEN);
    g_confirmOpen = false;
    Serial.println("[MAP] confirm NO -> dialog closed, task kept");
}

// 通用按钮工厂（中文标签用专属字库，避免方块）；用 align 定位，便于贴边
static lv_obj_t* mk_btn(lv_obj_t* parent, lv_align_t align, int x_off, int y_off,
                        int w, int h, const char* txt, lv_event_cb_t cb)
{
    lv_obj_t* b = lv_btn_create(parent);
    lv_obj_set_size(b, w, h);
    lv_obj_align(b, align, x_off, y_off);
    lv_obj_set_style_bg_color(b, lv_color_make(30, 30, 40), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_80, 0);
    lv_obj_t* l = lv_label_create(b);
    lv_label_set_text(l, txt);
    lv_obj_set_style_text_font(l, &ui_font_map, 0);   // ★ 中文字体
    lv_obj_center(l);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
    return b;
}

// ===================== 构建：把地图 LVGL 对象挂到 ui_Screen5 =====================
// 不再“只建一次”。由于 SquareLine 进出屏会 destroy/重建整屏（旧地图对象随之失效），
// 改为每次进入 Screen5 都经由 map_screen_enter() 重建：on_screen5_unloaded 离开时已释放旧对象，
// 此处新建并接管缩放滑块（事件按“是否同一对象”去重）。这样切走再切回一定是干净地图。
static void build_map_ui(void)
{
    // 防御性清理：若旧对象仍挂在当前屏（极少数 SCREEN_UNLOADED 未触发时），先删再建，避免堆叠
    if (g_mapImg && ui_Screen5 && lv_obj_get_parent(g_mapImg) == (lv_obj_t*)ui_Screen5) {
        lv_obj_del(g_mapImg);    g_mapImg = nullptr;
        lv_obj_del(g_devDot);    g_devDot = nullptr;
        lv_obj_del(g_destDot);   g_destDot = nullptr;
        lv_obj_del(g_routeLine); g_routeLine = nullptr;
        lv_obj_del(g_statusLbl); g_statusLbl = nullptr;
        lv_obj_del(g_locateBtn); g_locateBtn = nullptr;
        lv_obj_del(g_delBtn);    g_delBtn = nullptr;
        lv_obj_del(g_confirmBox); g_confirmBox = nullptr;  // 含内部子对象一并释放
        g_confirmLbl = g_confirmYes = g_confirmNo = nullptr;
        g_confirmOpen = false;
    }

    // 底图铺满整屏（不透明），但作为 Screen5 的**最底层背景**；
    // SquareLine 原有的坐标/预估路程标签与返回按钮都浮在地图之上，不被覆盖、仍可点击。
    g_mapImg = lv_img_create(ui_Screen5);
    lv_obj_align(g_mapImg, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_obj_set_size(g_mapImg, MAP_W, MAP_H);
    lv_obj_move_background(g_mapImg);   // 置于最底层，UI 元素浮于地图之上
    if (g_viewBufFront || g_viewBufBack) lv_img_set_src(g_mapImg, &g_dsc);

    // 矢量路线（青色线，置于底图之上、点之下）
    g_routeLine = lv_line_create(ui_Screen5);
    static lv_style_t line_style;
    lv_style_init(&line_style);
    lv_style_set_line_width(&line_style, 3);
    lv_style_set_line_color(&line_style, lv_color_make(0, 200, 255));
    lv_style_set_line_rounded(&line_style, true);
    lv_obj_add_style(g_routeLine, &line_style, 0);
    // 线对象需覆盖整屏并在自身面积以外也能绘制：否则默认 0×0 会被裁掉，
    // 且路线延伸到屏幕外时也会被 LVGL 裁掉、看起来像“断线”。
    lv_obj_set_size(g_routeLine, MAP_W, MAP_H);
    lv_obj_align(g_routeLine, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_obj_add_flag(g_routeLine, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    lv_obj_add_flag(g_routeLine, LV_OBJ_FLAG_HIDDEN);

    // 自身定位标记：画布绘制的水滴图标（白边蓝底，中央“我”），尖端指向定位点
    g_devDot = lv_canvas_create(ui_Screen5);
    lv_canvas_set_buffer(g_devDot, g_devBuf, DEV_W, DEV_H, LV_IMG_CF_TRUE_COLOR_ALPHA);
    lv_obj_set_style_bg_opa(g_devDot, LV_OPA_TRANSP, 0);   // 画布自身不绘背景，避免遮挡地图
    lv_obj_set_style_border_width(g_devDot, 0, 0);
    lv_obj_set_style_pad_all(g_devDot, 0, 0);
    draw_dev_marker();
    lv_obj_add_flag(g_devDot, LV_OBJ_FLAG_HIDDEN);

    // 目标标记：画布绘制的水滴图标（白边红底，中央“救”），尖端指向目的地
    g_destDot = lv_canvas_create(ui_Screen5);
    lv_canvas_set_buffer(g_destDot, g_destBuf, DEV_W, DEV_H, LV_IMG_CF_TRUE_COLOR_ALPHA);
    lv_obj_set_style_bg_opa(g_destDot, LV_OPA_TRANSP, 0);   // 画布自身不绘背景，避免遮挡地图
    lv_obj_set_style_border_width(g_destDot, 0, 0);
    lv_obj_set_style_pad_all(g_destDot, 0, 0);
    draw_dest_marker();
    lv_obj_add_flag(g_destDot, LV_OBJ_FLAG_HIDDEN);

    // 状态文字：置于底图之上、屏幕正下方居中（避开右下角“定位”与左下角“−”按钮）
    g_statusLbl = lv_label_create(ui_Screen5);
    lv_label_set_text(g_statusLbl, "");
    lv_obj_set_style_text_font(g_statusLbl, &ui_font_map, 0);
    lv_obj_set_style_text_color(g_statusLbl, lv_color_white(), 0);
    lv_obj_align(g_statusLbl, LV_ALIGN_BOTTOM_MID, 0, -8);


    // 返回按钮(ui_ImgButton11) 保持 SquareLine 原始位置不动（其事件切回 ui_Screen2）；
    // 因地图已置于最底层背景，原返回按钮浮于地图之上、仍可正常点击。

    // “定位”按钮：拉回视野到当前 GPS 所在处，放在屏幕右下角
    // （句柄存 g_locateBtn，供触摸避让：拖动滑块时不会误平移地图）
    g_locateBtn = mk_btn(ui_Screen5, LV_ALIGN_BOTTOM_RIGHT, -8, -8, 64, 30, "定位", on_locate);

    // “删除”按钮：取消网页下发的导航任务（位于“定位”按钮正上方，间距 6px）
    g_delBtn = mk_btn(ui_Screen5, LV_ALIGN_BOTTOM_RIGHT, -8, -(8 + 30 + 6), 64, 30, "删除", on_delete_click);

    // 删除确认弹窗（模态）：初始隐藏；点“删除”后弹出，确认才 navigation_cancel()
    g_confirmBox = lv_obj_create(ui_Screen5);
    lv_obj_set_size(g_confirmBox, 240, 130);
    lv_obj_align(g_confirmBox, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_style_bg_color(g_confirmBox, lv_color_make(28, 28, 38), 0);
    lv_obj_set_style_bg_opa(g_confirmBox, LV_OPA_90, 0);
    lv_obj_set_style_border_color(g_confirmBox, lv_color_make(0, 200, 255), 0);
    lv_obj_set_style_border_width(g_confirmBox, 2, 0);
    lv_obj_add_flag(g_confirmBox, LV_OBJ_FLAG_HIDDEN);   // 初始隐藏
    // 弹窗内提示文字（顶部）
    g_confirmLbl = lv_label_create(g_confirmBox);
    lv_label_set_text(g_confirmLbl, "确认删除该导航任务？");
    lv_obj_set_style_text_font(g_confirmLbl, &ui_font_map, 0);
    lv_obj_set_style_text_color(g_confirmLbl, lv_color_white(), 0);
    lv_label_set_long_mode(g_confirmLbl, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(g_confirmLbl, 210);
    lv_obj_align(g_confirmLbl, LV_ALIGN_TOP_MID, 0, 16);
    // “取消”按钮（左侧）
    g_confirmNo = mk_btn(g_confirmBox, LV_ALIGN_BOTTOM_LEFT, 16, -14, 90, 34, "取消", on_confirm_no);
    // “确认”按钮（右侧）
    g_confirmYes = mk_btn(g_confirmBox, LV_ALIGN_BOTTOM_RIGHT, -16, -14, 90, 34, "确认删除", on_confirm_yes);

    // 缩放滑块(ui_Slider1，SquareLine 生成)：位置直接映射 zoom，初始停在中间=市区比例(ZOOM_DEF)，
    // 右拖放大/左拖缩小，松手不回弹（停在哪代表当前级别）。拖动时由 map_view_refresh 做 LVGL 缩放
    // 变换预览（平滑、不黑屏），目标级瓦片就绪后才无缝切档。
    if (ui_Slider1) {
        // 仅在“尚未接管”或“滑块已被重建(指向旧对象)”时重新接管并挂事件，避免重复挂回调
        if (g_zoomSlider != ui_Slider1 || !g_sliderInit) {
            g_zoomSlider = ui_Slider1;
            g_sliderMin  = lv_slider_get_min_value(g_zoomSlider);
            g_sliderMax  = lv_slider_get_max_value(g_zoomSlider);
            g_sliderDragging = false;
            lv_slider_set_value(g_zoomSlider, zoom_to_slider(ZOOM_DEF), LV_ANIM_OFF);  // 初始停在中间(=市区 Z13)
            lv_obj_add_event_cb(g_zoomSlider, on_slider_press,   LV_EVENT_PRESSING, NULL);
            lv_obj_add_event_cb(g_zoomSlider, on_slider_release, LV_EVENT_RELEASED, NULL);
            g_sliderInit = true;
            Serial.printf("[MAP] 缩放滑块(ui_Slider1)已接管：初始居中=Z%d，右拖放大/左拖缩小、松手不回弹\n", ZOOM_DEF);
        } else {
            // 屏未重建、滑块仍有效：只复位到中间
            lv_slider_set_value(g_zoomSlider, zoom_to_slider(ZOOM_DEF), LV_ANIM_OFF);
        }
    } else {
        Serial.println("[MAP] WARN: ui_Slider1 为 NULL");
    }

    g_mapBuilt = true;
    Serial.println("[MAP] build_map_ui done (地图已挂到 ui_Screen5)");
}

// ===================== 初始化 =====================
void map_view_init(void)
{
    // ★ 2026-10-14k：路线折线点数组改到 PSRAM（1.6KB 内部 DRAM ⇒ PSRAM）
    g_linePts = (lv_point_t*)psram_alloc(sizeof(lv_point_t) * NAV_MAX_ROUTE_PTS);
    // 视口合成缓冲（PSRAM，常驻不释放）：双缓冲 A/B，front 供 LVGL 显示、back 供 core0 合成
    g_viewBufFront = (uint16_t*)heap_caps_malloc((size_t)MAP_W * MAP_H * 2, MALLOC_CAP_SPIRAM);
    g_viewBufBack  = (uint16_t*)heap_caps_malloc((size_t)MAP_W * MAP_H * 2, MALLOC_CAP_SPIRAM);
    g_viewMut = xSemaphoreCreateMutex();   // 保护前台指针交换（消除 core0 写 / core1 读 并发撕裂崩溃）
    // 自身定位标记画布缓冲（RGBA，DRAM 常驻不释放；LVGL 画布绘制须直接读写，不放大 PSRAM）
    g_devBuf = (uint8_t*)malloc((size_t)DEV_W * DEV_H * 4);
    // 目标标记画布缓冲（同款水滴，红底“救”）
    g_destBuf = (uint8_t*)malloc((size_t)DEV_W * DEV_H * 4);
    // 瓦片缓存（PSRAM，常驻不释放）
    int tileOk = 0;
    for (int i = 0; i < TILE_CACHE_N; i++) {
        g_tiles[i].buf = (uint16_t*)heap_caps_malloc((size_t)TILE_SIZE * TILE_SIZE * 2, MALLOC_CAP_SPIRAM);
        if (g_tiles[i].buf) tileOk++;
        g_tiles[i].valid = false;
        g_tiles[i].busy = false;
        g_tiles[i].stamp = 0;
        g_tiles[i].x = g_tiles[i].y = 0;
        g_tiles[i].z = 0;
    }
    g_useSeq = 0;
    // ★ 诊断：缓存由 12 扩到 20（+1MB PSRAM）。若 tileOk < TILE_CACHE_N 说明 PSRAM 吃紧，
    //   应调回较小值，否则拿不到 buf 的槽会让对应瓦片永远拉不下来（fetch_tile 见 NULL 直接 false）。
    Serial.printf("[MAP] 瓦片缓存 %d 槽，已分配 %d（PSRAM 剩余 %u KB）\n",
                  (int)TILE_CACHE_N, tileOk, (unsigned)(ESP.getFreePsram() / 1024));
    // 初始底色填深蓝灰，避免首帧黑屏（前后台都填）
    if (g_viewBufFront) {
        for (int i = 0; i < MAP_W * MAP_H; i++) g_viewBufFront[i] = TILE_BG_RGB565;
    }
    if (g_viewBufBack) {
        for (int i = 0; i < MAP_W * MAP_H; i++) g_viewBufBack[i] = TILE_BG_RGB565;
    }
    g_dsc.header.cf = LV_IMG_CF_TRUE_COLOR;   // RGB565（与 LV_COLOR_DEPTH 16 一致）
    g_dsc.header.w  = MAP_W;
    g_dsc.header.h  = MAP_H;
    g_dsc.data_size = MAP_W * MAP_H * 2;
    g_dsc.data      = (const uint8_t*)(g_viewBufFront ? g_viewBufFront : g_viewBufBack);

    // 给 ui_Screen5 挂“进入/离开”回调：每次进屏重建并复位地图、离开时释放旧对象。
    // 根治“在 GPS 屏停留较久后切走再切回黑屏”——SquareLine 进出屏会重建整屏，
    // 旧地图对象随之失效，必须重新构建；同时复位缩放变换、强制重绘重拉。
    // （ui_Screen5 在 ui_init 时已创建，此处挂一次即可随屏持久；即便万一屏被重建，
    //   map_view_refresh 的 active 跳变也会兜底调用 map_screen_enter。）
    if (ui_Screen5) {
        lv_obj_add_event_cb(ui_Screen5, on_screen5_loaded,   LV_EVENT_SCREEN_LOADED,   NULL);
        lv_obj_add_event_cb(ui_Screen5, on_screen5_unloaded, LV_EVENT_SCREEN_UNLOADED, NULL);
    }

    // 启动 core0 拉图任务
    // ⚠️ 栈必须 ≥10240：map_task 每次拉图都要在栈上构造 WiFiClient + HTTPClient，
    //    与 net_task 同款对象；net_task 用它 10240 才不溢出，6144 会栈溢出→内存损坏→黑屏重启。
    static TaskHandle_t hMapTask = NULL;
    xTaskCreatePinnedToCore(map_task, "map_task", 10240, NULL, 3, &hMapTask, 0);
    memDiagRegister("map_task", hMapTask, 10240);   // 常驻任务，登记后主循环会打它的栈水位
}
