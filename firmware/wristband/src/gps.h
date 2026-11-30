#ifndef GPS_MODULE_H
#define GPS_MODULE_H

#include <HardwareSerial.h>

// ===== 引脚（用户实测接线）=====
// ESP32-S3 GPIO41 → 模块 TX（所以 ESP32 的 RX 引脚 = 41，接收模块发来的数据）
// ESP32-S3 GPIO42 → 模块 RX（所以 ESP32 的 TX 引脚 = 42，发指令给模块）
// 注意：DX-CT511N 是 4G+GPS 二合一模块，GPS 默认关闭，需先发 AT 指令激活（见 gps.cpp）。
// 坐标获取方式：持续接收 NMEA 推流，由 TinyGPSPlus 解析（见 gps.cpp 的 gps_update）。
// 供电：模块为 5V，仅用 USB 给开发板只能出 3.3V，需另接 7.4V 外接电源；三个 GND 都要接。
// 定位：GPS 只有室外才有信号，需把模块放到窗外。
#define PIN_GPS_RX 41
#define PIN_GPS_TX 42
#define GPS_BAUD_RATE 115200
#define GPS_UART_NUM 1

// 高德「Web服务」Key（逆地理编码用）。请到 高德开放平台→创建应用→添加Key→服务平台选“Web服务” 获取，
// 把下面引号里的占位字符串替换成你自己的 Key 即可。免费额度约 5000~10000 次/天、QPS≤10。
// 注意：Key 属于私密凭证，不要提交到公开仓库。
// 2026-10-17 更换：旧 key 开了 IP 白名单（只放行服务器 116.70.110.39），
//   设备出口 IP 123.152.213.19 被拒 INVALID_USER_IP(10005) ⇒ 路线规划永远失败。
//   新 key 为「Web服务」类型、IP 白名单留空；已实测 步行规划 / 地理编码 / 静态地图 三项均正常。
#define AMAP_KEY "2adadaf3890952ad41a22d35eabe9599"

extern HardwareSerial SerialGPS;

extern bool   g_gps_ready;   // AT 模式进入 + GPS 配置是否成功
extern bool   g_gps_fix;     // 当前是否有有效定位
extern double g_gps_lat;     // 纬度
extern double g_gps_lng;     // 经度
extern int    g_gps_sats;    // 可见卫星数
extern float  g_gps_speed;   // 速度 km/h
extern char   g_gps_addr[160]; // 逆地理编码得到的文字地址（高德，GCJ-02 坐标系）

void  gps_init(void);        // 同步初始化：开串口 → 进 AT 模式 → 激活 GPS（内含约 5s 阻塞延时）
void  gps_start(void);        // 异步初始化：在 core0 后台任务里跑 gps_init，避免开机黑屏
void  gps_update(void);      // 主循环调用：把串口 NMEA 喂给 TinyGPSPlus 并刷新全局
bool  gps_has_fix(void);
// 生成可播报/显示的定位串（无定位时返回提示语）
void  gps_location_str(char* buf, size_t n);
// 逆地理编码：把当前 WGS-84 经纬度→GCJ-02 后请求高德，得到文字地址存入 g_gps_addr。
// 自带节流（<30s 且移动<100m 跳过），需 WiFi；内部走 g_netMutex 与语音上传串行，避免 SSL 内存竞争。
// 由 net_task 周期调用；返回 true 表示本次成功拿到地址。
bool  gps_reverse_geocode(void);
// 把当前经纬度刷到 screen5 的 label59(经度)/label60(纬度)；
// 仅当 screen5 已加载（标签非空）才更新，离开后标签被销毁则自动跳过。
void  screen5_update_gps(void);
// 北京时间字符串（UTC+8），无时间则返回空串
void  gps_beijing_time(char* buf, size_t n);
// WGS-84 → GCJ-02（火星坐标）转换：GPS 模块输出 WGS-84，高德等国内地图用 GCJ-02。
// 供导航模块把当前 GPS 坐标转成高德坐标系后再请求路径规划。
void  wgs84_to_gcj02(double wlat, double wlon, double* glat, double* glon);

#endif
