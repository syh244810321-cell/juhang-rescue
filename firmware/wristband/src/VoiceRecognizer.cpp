#include "VoiceRecognizer.h"
#include "ui.h"
#include "ai_chat.h"        // DeepSeek 智能聊天：AI 模式开启时语音直接进聊天
#include "ui_helpers.h"
#include "ws2812.h"
#include "tempwet.h"
#include "wifi_ntp.h"
#include "gps.h"           // GPS：gps_has_fix / g_gps_addr / g_gps_lat / g_gps_lng（语音“我在哪”播报地址）
#include "AudioManager.h"
#include "qmc_compass.h"
#include "heart_spo2.h"   // 复用 heart_data / spo2_data 全局读数
#include "power_mgr.h"    // 低功耗：语音活动期间保持 CPU 全速（见 power_mgr_cpu_hold）
#include "brightness.h"   // 语音调节屏幕亮度
#include "psram_alloc.h"  // 大缓冲统一分配（优先 PSRAM，见该头文件说明）
#include <cstdio>
#include <cstring>
#include <cctype>
#include <driver/i2s.h>
#include <WiFiClientSecure.h>
#include <ArduinoJson.h>
#include <esp_heap_caps.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"   // xSemaphoreTake/Give + SemaphoreHandle_t（配合 ai_chat 的全局网络锁）
extern SemaphoreHandle_t g_netMutex;   // 定义见 ai_chat.cpp；串行化跨核 TLS，避免堆被并发挤爆
// ==================== 状态 ====================
static enum { S_IDLE, S_RECORD, S_UPLOAD, S_PROCESS, S_ERR } g_st = S_IDLE;
// ---- ASR 上传看门狗 ----
// asr_upload 内部用阻塞式 TLS connect/read，若网络抖动(connect 被黑洞/握手卡死)会永久阻塞，
// 导致整个 voice 任务卡在 S_UPLOAD、麦克风不再监听("怎么喊都没反应")。
// 解决办法：把 asr_upload 放到独立任务里跑，主循环只轮询结果并设 25s 硬超时；
// 超时则强制回到监听，被遗弃的上传任务会在自身的 connect/read 超时后自行退出并释放 socket。
static TaskHandle_t g_asr_task   = NULL;
static bool        g_asr_done   = false;
static bool        g_asr_ok     = false;
static bool        g_asr_pending= false;   // 有上传任务在跑（即使看门狗已超时，也别让 S_IDLE 抢 g_buf）
static unsigned long g_asr_launch_ms = 0;
// ★ 2026-10-14j：本次 ASR 是否因"堆不足"被放弃。asr_up 任务在 core0 置位、voice 任务在 core1 读取，
//   用于把"没反应"变成一句明确的 TTS 提示（用户侧否则只看到"喊了没反应"）。
static volatile bool g_asr_lowmem = false;
// 看门狗缩短到 12s：原 25s 过长，网络差时遗弃任务(持 64KB g_buf+TLS 缓冲)长期滞留，
// 叠加碎片化会拖垮全局堆直至 esp-sha Failed to allocate → PANIC 重启（见 build21 日志）。
#define ASR_WATCHDOG_MS 12000
static bool asr_upload();   // 前向声明：asr_task_func 在其后定义，需先声明
static void asr_task_func(void*) {
    g_asr_ok = asr_upload();   // asr_upload 收尾会自行 free(g_buf) 并置 NULL，不会与主循环争用
    g_asr_done = true;
    g_asr_task = NULL;
    vTaskDelete(NULL);
}
static uint8_t*  g_buf = NULL;
static int       g_bytes = 0;
static uint32_t  g_t0 = 0;
static char      g_token[160];
static char      g_text[256];
static char      g_cuid[20];
static uint32_t  g_token_expire = 0;
static int       g_vad_cnt = 0;
static uint32_t  g_rec_sil_ms = 0;   // 录音中累计静音时长（用于句末“说完”检测）
static bool      g_rec_spoke = false;// 录音中是否已检测到有效语音
static float     g_chunk_rms = 0;    // record_chunk 算出的本帧 RMS（高通滤波后），供句末检测
// ★ 预滚环形缓冲：常驻保留最近 PREROLL_MS 的（高通滤波后）样本；VAD 触发时垫进 g_buf 补回句首。
//   ★★ 2026-10-14k：从 .bss 静态数组改为【PSRAM 动态分配】。
//   原因（实测，见 main.cpp heapTag 打点）：内部 DRAM 开机只剩 84KB，而 ASR/遥测 TLS 门槛是 70KB，
//   属于擦线通过。本缓冲是 8KB 内部 DRAM 的常驻占用，改放 PSRAM 可把余量让给 TLS 握手。
//   访问频率低（8kHz 写一个 int16）且不在中断里，PSRAM 延迟无影响。
static int16_t*  g_pre = NULL;       // PSRAM；分配失败回落内部 RAM；双失败为 NULL（下方使用处均有判空）
static uint32_t  g_pre_w = 0;        // 环形写指针（指向下一个待写位置 = 最旧样本）
// 抗风扇/气流噪声：高通滤波状态 + 录音过程能量包络（用于“稳态噪声”判定）
static int32_t   g_hp_in = 0, g_hp_out = 0;   // 1 极点高通滤波器的前/后向状态
static float     g_env_sum = 0;               // 各帧 RMS 之和（算均值用）
static int32_t   g_env_cnt = 0;               // 帧数
static float     g_env_max = 0;               // 帧 RMS 峰值
static int32_t   g_env_active = 0;            // “有声”帧数（RMS>ENV_ACTIVE_FLOOR）
// 指令模式（两步对话）+ TTS 防回授
static bool      g_cmd_mode = false;     // 唤醒后是否在等待指令
static uint32_t  g_cmd_timeout = 0;      // 指令模式超时时刻
static uint32_t  g_tts_cooldown = 0;     // TTS 播报后的冷却结束时刻
static bool      g_tts_was_playing = false;  // 上一 tick 是否在播 TTS（用于检测“播放刚结束”并重新起算冷却）
// ==================== 工具 ====================
static bool get_token();   // 前向声明：tts_speak 可能在 token 缺失时 best-effort 刷新
static String urlenc(const char* s) {
    String r; r.reserve(strlen(s)*3);
    while (*s) {
        unsigned char c = *s;
        if (isalnum(c)||c=='-'||c=='_'||c=='.'||c=='~') r+=(char)c;
        else { char h[4]; snprintf(h,4,"%%%02X",c); r+=h; }
        s++;
    }
    return r;
}
void tts_speak(const char* txt) {
    if (!txt || !*txt) return;
    // 纯网页指令场景下，设备可能尚未做过语音识别 → 百度 token 为空或已过期；
    // 这里 best-effort 刷新一次（仅堆充足时尝试，避免 TLS OOM 引发重启）。
    // 注意：本函数可能被 navigation_task 在已持有 g_netMutex 时调用，
    // 故不再二次加锁（net_task 的 TLS 已由调用方持有的锁串行化）。
    if (!g_token[0] || millis() > g_token_expire) {
        if (ESP.getFreeHeap() > 80000) get_token();
    }
    if (!g_token[0]||!g_cuid[0]) return;
    // 用 String 拼接，避免固定缓冲溢出：AI 回答较长，urlenc 后 URL 远超原 512 字节，
    // 旧代码用 snprintf 到定长 url[512] 会被静默截断成残缺 URL → 百度拒绝返回音频 → 喇叭无声。
    // ★ 2026-10-20 vol=15：百度 TTS 的 vol 取值 0~15（默认 5），合成端直接放大 10dB 左右，
    //   比在本地给 I2S 做数字增益更干净（本地已 setVolume(21) 打满，再抬只会削顶失真）。
    String url = String("http://tsn.baidu.com/text2audio?tex=")
               + urlenc(txt)
               + "&tok=" + g_token
               + "&cuid=" + g_cuid
               + "&ctp=1&lan=zh&per=0&spd=5&pit=5&vol=15&aue=3";
    set_voice(url);
    g_tts_cooldown = millis() + TTS_COOLDOWN_MS;   // 防喇叭声被麦克风回授
}
// 录音缓冲优先放 PSRAM，避免占用宝贵的内部 DRAM（SSL/TLS 需要连续内存）
static uint8_t* alloc_buf(size_t n) {
    uint8_t* p = (uint8_t*)heap_caps_malloc(n, MALLOC_CAP_SPIRAM);
    if (!p) p = (uint8_t*)malloc(n);
    return p;
}
// ==================== 百度 Token ====================
static bool get_token() {
    if (WiFi.status()!=WL_CONNECTED) { Serial.println("[语音] Token 放弃：WiFi 未连接"); return false; }
    WiFiClientSecure s; s.setInsecure();
    s.setTimeout(8000);          // 读写超时兜底
    s.setHandshakeTimeout(8000); // TLS 握手超时，防止半开连接永久卡死
    // DNS 预解析为 IP：避免 connect() 内部同步 DNS 在 fd/网络紧张时永久阻塞
    IPAddress ip;
    if (!WiFi.hostByName("aip.baidubce.com", ip) || ip == IPAddress(0,0,0,0)) {
        Serial.println("[语音] Token 失败：DNS 无法解析 aip.baidubce.com（检查路由器/外网）");
        return false;
    }
    if (!s.connect(ip, 443)) {
        Serial.println("[语音] Token 失败：TCP/TLS 被中止（fd 紧张或网络策略拦截）");
        s.stop();   // 连接失败也要回收 socket，避免 fd 泄漏
        return false;
    }
    String p = "/oauth/2.0/token?grant_type=client_credentials&client_id=" BAIDU_API_KEY "&client_secret=" BAIDU_SECRET;
    s.print("GET "+p+" HTTP/1.1\r\nHost: aip.baidubce.com\r\nConnection: close\r\n\r\n");
    String body; unsigned long t=millis()+6000;
    while (millis()<t) { while(s.available()){body+=(char)s.read();t=millis()+2000;} if(!s.connected()&&!s.available())break; delay(10); }
    s.stop();
    int js=body.indexOf('{');
    if (js<0) return false;
    JsonDocument d; deserializeJson(d,body.substring(js));
    const char* tok=d["access_token"]; if(!tok) return false;
    strlcpy(g_token,tok,sizeof(g_token));
    int exp=d["expires_in"]|2592000;
    g_token_expire=millis()+(uint32_t)(exp-3600)*1000UL;
    return true;
}
// ==================== Base64 ====================
static const char B64[]="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
static bool b64_post(WiFiClientSecure& cl, const uint8_t* data, size_t len) {
    char buf[512]; int pos=0; bool allOk=true;
    auto flush=[&](){ if(pos>0){ size_t w=0; while(w<(size_t)pos){size_t n=cl.write((uint8_t*)buf+w,pos-w); if(!n){allOk=false; break;} w+=n;} pos=0; }};
    for (size_t i=0;i<len;i+=3) {
        uint32_t t=((uint32_t)data[i])<<16;
        if(i+1<len)t|=((uint32_t)data[i+1])<<8;
        if(i+2<len)t|=data[i+2];
        buf[pos++]=B64[(t>>18)&0x3F]; buf[pos++]=B64[(t>>12)&0x3F];
        buf[pos++]=((i+1<len)?B64[(t>>6)&0x3F]:'=');
        buf[pos++]=((i+2<len)?B64[t&0x3F]:'=');
        if(pos>=500) flush();
    }
    flush();
    return allOk;   // false=写入被 TLS 层中断（对端断开/SSL 错误），发送不完整
}
// 把 QMC5883 的 16 方位英文代码转成中文播报词
static const char* dir_to_cn(const char* d) {
    if (!d || !d[0]) return "未知";
    if (!strcmp(d,"N"))   return "正北";
    if (!strcmp(d,"NNE")) return "北东北";
    if (!strcmp(d,"NE"))  return "东北";
    if (!strcmp(d,"ENE")) return "东东北";
    if (!strcmp(d,"E"))   return "正东";
    if (!strcmp(d,"ESE")) return "东东南";
    if (!strcmp(d,"SE"))  return "东南";
    if (!strcmp(d,"SSE")) return "南东南";
    if (!strcmp(d,"S"))   return "正南";
    if (!strcmp(d,"SSW")) return "南西南";
    if (!strcmp(d,"SW"))  return "西南";
    if (!strcmp(d,"WSW")) return "西西南";
    if (!strcmp(d,"W"))   return "正西";
    if (!strcmp(d,"WNW")) return "西西北";
    if (!strcmp(d,"NW"))  return "西北";
    if (!strcmp(d,"NNW")) return "北西北";
    return d;
}
// 唤醒词别名全集（★ 2026-10-14 合并；用户确认实际喊的是“炬航助手”）
//   ⚠️ 此前这张表只剩“大狗”系列 ⇒ 喊“炬航助手”永远唤不醒，是“外面语音不灵敏”的根因。
//   ① “炬航助手”系列：8k ASR 对四字词的误听集中在声母/韵母相近字上，按实测常见组合穷举：
//       炬/巨/具/聚/句（ju） · 航/行/杭（hang/xing） · 助手/助守（shou）
//      另外句首首字常被吞（“航助手…”），由 find_wake() 的“首字之后整段”容错兜住。
//   ② “大狗”系列：更早期使用的短唤醒词，保留兜底，避免回退成“喊了没反应”。
static const char* WAKE_WORDS[] = {
    "炬航助手","巨航助手","具航助手","聚航助手","句航助手","举航助手","桔航助手",
    "炬行助手","巨行助手","具行助手","聚行助手","句行助手","举行助手",
    "炬杭助手","巨杭助手","具杭助手","聚杭助手",
    "炬航助守","巨航助守",
    "大狗","大哥","大多","苟苟","大苟",
    NULL
};

// ★★ 2026-10-14h：核心尾巴兜底 ★★
//   实测（wb_voice11）：用户喊"炬航助手打开灯光"，百度 8k ASR 返回 **"据行助手打开灯光"**——
//   首字被听成"据"，而别名表里只有 炬/巨/具/聚/句/举/桔 ⇒ 匹配失败 ⇒ 整句被"未唤醒"忽略
//   ⇒ 用户侧就是"说什么都没有反应"。
//   "炬"的同音/近音字（炬/巨/具/聚/句/举/桔/据/居/剧/距/拒/苣…）**穷举是追不完的**，
//   而同音误认在 ASR 里是**随机**发生的（同一句话每次可能不同）⇒ 必须在结构上兜住。
//
//   中文日常语料里"X航助手 / X行助手"几乎不出现，故只要句中含下列 3 字核心即判为唤醒。
//   例外排除见 WAKE_CORE_EXCLUDE_PREV（防"导航助手/领航助手"这类既有词误触发）。
static const char* WAKE_CORES[] = {
    "航助手","行助手","杭助手",
    "航助守","行助守",
    "航注手","行注手",   // ASR 把"助"听成"注"的情况
    NULL
};
// 若核心尾巴之前紧邻的汉字属于下面集合，说明是既有词（导航助手/领航助手…），不算唤醒。
static const char* WAKE_CORE_EXCLUDE_PREV[] = {
    "导","领","起","民","通","远","首","巡","试","教","医","飞","宇",
    NULL
};
// 判断 text 中 pos 位置之前紧邻的一个 UTF-8 字符是否属于排除集
static bool wake_core_prev_excluded(const char* text, const char* pos) {
    if (!text || !pos || pos <= text) return false;
    const unsigned char* p = (const unsigned char*)pos - 1;
    // 回溯到该字符的首字节（UTF-8 续字节高两位为 10）
    while (p > (const unsigned char*)text && ((*p & 0xC0) == 0x80)) p--;
    for (int i = 0; WAKE_CORE_EXCLUDE_PREV[i]; i++) {
        if (strncmp((const char*)p, WAKE_CORE_EXCLUDE_PREV[i],
                    strlen(WAKE_CORE_EXCLUDE_PREV[i])) == 0) return true;
    }
    return false;
}
// UTF-8 辅助：返回以 p 起始字符的字节长度（非法续字节按 1 处理）
static int utf8_len(const unsigned char* p) {
    unsigned char c = *p;
    if (c < 0x80) return 1;
    if ((c & 0xE0) == 0xC0) return 2;
    if ((c & 0xF0) == 0xE0) return 3;
    if ((c & 0xF8) == 0xF0) return 4;
    return 1;
}
// 判断以 p 起始的字符是否为“空白/中英文标点”。必须按【整字符】比较——
// 旧实现用单字节 strchr 比对含多字节全角标点的集合，会把 CJK 字的续字节
// (如 开=E5 BC 80 的 BC/80，恰是全角标点 。/： 的续字节) 误判成标点而整段吃掉。
static bool is_skip_char(const char* p) {
    unsigned char c = (unsigned char)*p;
    if (c==' '||c=='\t'||c=='\r'||c=='\n'||c==','||c=='.'||c=='!'||c=='?'||
        c==';'||c==':'||c=='"'||c=='\''||c=='`') return true;
    if (strncmp(p,"，",3)==0||strncmp(p,"、",3)==0||strncmp(p,"。",3)==0||
        strncmp(p,"！",3)==0||strncmp(p,"？",3)==0||strncmp(p,"；",3)==0||
        strncmp(p,"：",3)==0) return true;
    return false;
}
// 在整句中查找唤醒词（不再要求句首），命中返回【唤醒词字面量】本身
// （注意：返回 WAKE_WORDS 中的字符串常量，不是 text 内指针；
//  这样调用方用 strlen() 取到的是字面量真实长度，避免误用 text 内指针导致越界）
static const char* find_wake(const char* text) {
    if (!text || !*text) return NULL;
    // 1) 完整别名匹配（句首/句中/句尾均可，命中即返回字面量）
    for (const char** p = WAKE_WORDS; *p; p++) {
        if (strstr(text, *p)) return *p;   // 命中即返回字面量
    }
    // 2) 容错：百度 8kHz ASR 常把唤醒词首字“炬”吃掉，只剩后续字
    //    （如“炬航助手打开灯”→“航助手打开灯…”、“炬行助手…”→“行助手…”）。
    //    唤醒词必在句首说出，故若去前导空白/标点后文本以某别名的【首字之后整段】开头，
    //    即判定为“漏识首字、仍唤醒”。仅取句首，杜绝句中含该字的闲聊误触发。
    const char* t = text;
    while (*t && is_skip_char(t)) t += utf8_len((const unsigned char*)t);  // 跳过前导空白/标点
    if (!*t) return NULL;
    for (const char** p = WAKE_WORDS; *p; p++) {
        const char* a = *p;
        int alen = (int)strlen(a);
        if (alen < 2) continue;                                       // 仅对≥2字别名取“首字之后的剩余整段”
        const char* tail = a + utf8_len((const unsigned char*)a);     // 跳到别名第二字首字节（剩余“航助手…”）
        int slen = (int)strlen(tail);                                 // 用剩余整段长度（兼容 4 字唤醒词：首字被吞→“航助手”仍唤醒）
        if (strncmp(t, tail, slen) == 0) return tail;                // 返回“首字之后”的字面量，供剥离
    }
    // 3) ★ 核心尾巴兜底（首字同音字无法穷举，见 WAKE_CORES 注释）
    //    实测把"炬航助手"识别成"据行助手"，首字完全变了但"行助手"核心保留 ⇒ 按核心判定。
    for (const char** c = WAKE_CORES; *c; c++) {
        const char* hit = text;
        while ((hit = strstr(hit, *c)) != NULL) {
            if (!wake_core_prev_excluded(text, hit)) return *c;      // 返回核心字面量，供 strip 剥离
            hit += 1;                                                // 该位置属"导航助手"等既有词，继续向后找
        }
    }
    return NULL;
}
// 从整句剔除唤醒词（无论句首/句中/句尾），剩余部分作为指令文本。
// 解决 ASR 把“炬航助手开灯”识别成“开灯炬航助手”时（唤醒词落在句尾），
// 旧逻辑只取唤醒词之后的内容→得到空串→只播报“我在”却不执行指令的问题。
static void strip_wake_word(const char* text, const char* wake, char* out, size_t cap) {
    out[0] = 0;
    if (!text || !*text || cap < 2) return;
    if (!wake || !*wake) { strncpy(out, text, cap-1); out[cap-1]=0; return; }
    // 用 strstr 定位唤醒词，再拼接其前后的文本（句首/句中/句尾都正确）
    const char* pos = strstr(text, wake);
    if (!pos) { strncpy(out, text, cap-1); out[cap-1]=0; return; }   // 未找到：原样返回
    const char* after = pos + strlen(wake);
    size_t o = 0;
    for (const char* q = text; q < pos && o + 1 < cap; q++) out[o++] = *q;   // 唤醒词之前
    for (const char* q = after; *q && o + 1 < cap; q++)        out[o++] = *q;  // 唤醒词之后
    out[o] = 0;
    // 去尾随空白/标点：按“整 UTF-8 字符”删除。先回退到字符首字节再判定整字符是否标点，
    // 避免把前一个 CJK 字的续字节误当成标点吃掉（修复“大狗把灯打开”→“把灯打”的残缺问题）。
    while (o > 0) {
        int start = (int)o - 1;
        while (start > 0 && (((unsigned char)out[start]) & 0xC0) == 0x80) start--; // 回到字首字节
        if (is_skip_char(&out[start])) o = (size_t)start; else break;
    }
    out[o] = 0;
    // 去首部空白/标点（整字符）
    size_t lead = 0;
    while (lead < o) {
        int cl = utf8_len((const unsigned char*)&out[lead]);
        if (lead + (size_t)cl > o) break;
        if (is_skip_char(&out[lead])) lead += (size_t)cl; else break;
    }
    if (lead > 0) { memmove(out, out + lead, o - lead + 1); o -= lead; }
}
// 判定是否为“噪声/无效”输入：环境杂音被误识别成重复语气词（嗯嗯嗯/啊啊啊）、
// 过短、或无任何有意义内容。这类输入不应发给 AI，避免挤掉真实问题或产生无意义回答。
// （AI 聊天模式下每条识别结果都直接进 AI，所以必须在入口处先剔除噪声，否则环境杂音
//  会不断触发一次无意义问答、把真正的问题覆盖掉。）
static bool is_junk_question(const char* t)
{
    if (!t || !*t) return true;
    char s[256];
    strip_wake_word(t, find_wake(t), s, sizeof(s));   // 先剥离唤醒词
    // 去掉中英文标点和空白，得到纯内容（按整 UTF-8 字符跳过，避免吃掉 CJK 续字节）
    char clean[256]; int ci = 0;
    for (const char* p = s; *p && ci < (int)sizeof(clean)-4; ) {
        if (is_skip_char(p)) { p += utf8_len((const unsigned char*)p); continue; }
        int cl = utf8_len((const unsigned char*)p);
        for (int i=0; i<cl && ci < (int)sizeof(clean)-1; i++) clean[ci++] = p[i];
        p += cl;
    }
    clean[ci] = 0;
    if (clean[0] == 0) return true;
    // 统计有意义字符（CJK/字母/数字）与“不同 CJK 字符”数量
    int meaningful = 0, cjk = 0; unsigned char seen[32] = {0};
    for (const char* p = clean; *p; ) {
        unsigned char c = (unsigned char)*p;
        if ((c & 0xE0) == 0xE0) {
            meaningful++; cjk++;
            int h = ((unsigned)c ^ ((unsigned)*(p+1)<<2) ^ ((unsigned)*(p+2)<<4)) & 31;
            seen[h] = 1; p += 3;
        } else if ((c & 0xC0) == 0xC0) { meaningful++; p += 2; }
        else if (isalnum(c))          { meaningful++; p++; }
        else p++;
    }
    if (meaningful < 2) return true;             // 过短（单字“嗯”/纯标点已剔除）→ 噪声
    int distinct = 0; for (int i=0;i<32;i++) if (seen[i]) distinct++;
    if (cjk >= 3 && distinct <= 1) return true;  // 仅由单一音节重复构成（嗯嗯嗯嗯）→ 语气词噪声
    return false;
}
// 解析是否为“智能AI聊天”开关指令：out_enable=true 表示打开，false 表示关闭；命中返回 true。
// 触发词：含“聊天”或“智能AI”，且带开/关动词（打开/开启/启动/进入 / 关闭/关掉/退出/停止）；
// 仅有“聊天/智能AI”无动词时默认打开。
static bool parse_ai_toggle(const char* cmd, bool* out_enable) {
    bool hasChat = strstr(cmd,"聊天") || strstr(cmd,"智能AI") ||
                   (strstr(cmd,"智能") && strstr(cmd,"AI"));
    if (!hasChat) return false;
    bool open  = strstr(cmd,"打开")||strstr(cmd,"开启")||strstr(cmd,"启动")||strstr(cmd,"进入");
    bool close = strstr(cmd,"关闭")||strstr(cmd,"关掉")||strstr(cmd,"退出")||strstr(cmd,"停止");
    if (open && !close)      { *out_enable = true;  return true; }
    if (close && !open)      { *out_enable = false; return true; }
    *out_enable = true;      // 只说“聊天/智能AI”无动词 → 默认打开
    return true;
}
// ★★ 2026-10-17 已删除 is_query_intent()「免唤醒隐式查询」闸门。
//   旧逻辑：未喊唤醒词，只要句中出现 温度/湿度/天气/心率/血氧/位置 等词，就直接 do_cmd() 执行 → 播报。
//   实测后果：对着设备随口说一句“温度”就会播报（闲聊、电视声、旁边人说话同样会误触发）。
//   现按用户要求改为：**任何指令都必须先说“炬航助手”**，未唤醒一律静默忽略。
//   ⚠️ 想恢复免唤醒（提高灵敏度、牺牲抗误触）时，把下面的 keys 表和 S_PROCESS 里的调用一起加回来即可；
//      历史实现见同目录 VoiceRecognizer.cpp.bak_20261014h 第 325 行。
// static bool is_query_intent(const char* t) {
//     if (!t || !*t) return false;
//     const char* keys[] = {"温湿","温度","湿度","几度","多少度","天气","气温",
//                           "心率","血氧","朝向","方向","指南针","罗盘","方位",
//                           "位置","定位","经纬度","我在哪","我的位置", NULL};
//     for (const char** k = keys; *k; k++) if (strstr(t, *k)) return true;
//     return false;
// }

// ==================== 同音/近音纠错 ====================
// 百度 8kHz ASR 在风扇/环境噪声下，常把指令词听成同音或近音字，导致命令匹配失败。
// 本表仅收录【误识形式在口语中极罕见】的替换，避免误伤正常语句；解析前对命令文本做归一化。
// 注意：仅作用于命令解析（do_cmd），不用于 AI 自由聊天，以免把自然语言改坏。
static const struct { const char* wrong; const char* right; } PHONETIC_FIX[] = {
    // ⚠️ 顺序有讲究：**长词条必须排在短词条之前**。旧表把 {"天汽","天气"} 排在
    //    {"天汽预报","天气预报"} 之前，第一次替换就把“天汽预报”变成“天气预报”，
    //    后面的长词条永远匹配不到（虽然结果凑巧相同，但逻辑是错的）。改为一律长词优先。
    // 天气/气温（长词条优先）
    {"天汽预报","天气预报"}, {"天启预报","天气预报"},
    {"天启","天气"}, {"天汽","天气"}, {"天器","天气"}, {"气瘟","气温"},
    // 温度/湿度
    {"温渡","温度"}, {"问度","温度"}, {"问肚","温度"},
    {"师度","湿度"}, {"湿渡","湿度"}, {"使度","湿度"},
    // 心率/血氧（★ 这几条最关键：命中与否直接决定“隐式查询”整句能不能过闸门）
    {"新绿","心率"}, {"心绿","心率"}, {"新率","心率"}, {"辛率","心率"},
    {"心录","心率"}, {"信率","心率"}, {"星率","心率"},
    {"血养","血氧"}, {"学氧","血氧"}, {"学痒","血氧"}, {"血痒","血氧"},
    {"血阳","血氧"}, {"学阳","血氧"}, {"雪氧","血氧"},
    // 求救/紧急
    {"球九","求救"}, {"求九","求救"},
    {"紧鸡","紧急"}, {"紧集","紧急"},
    // 指南针/罗盘/朝向/方位
    {"指难针","指南针"}, {"纸南针","指南针"}, {"指蓝针","指南针"},
    {"罗潘","罗盘"},
    {"潮向","朝向"}, {"超向","朝向"},
    // ★ 2026-10-20：用户实测问“我现在朝向哪里”无反应。8k ASR 对“朝向(chao xiang)”
    //   的误听集中在 zhao/chao 混淆（“朝”被听成同音的“招/找/照”）与 xiang 的弱化上，
    //   下面几条都是口语里几乎不会出现的组合，加了不会误伤别的指令。
    {"朝相","朝向"}, {"朝想","朝向"}, {"朝像","朝向"},
    {"招向","朝向"}, {"找向","朝向"}, {"照向","朝向"},
    {"方为","方位"}, {"房位","方位"}, {"方伟","方位"}, {"方卫","方位"},
    // 定位/经纬度
    {"顶位","定位"}, {"钉位","定位"},
    {"精纬度","经纬度"}, {"经伟度","经纬度"},
    // 亮度/背光/屏幕
    {"亮渡","亮度"}, {"北光","背光"},
    {"跳亮","调亮"}, {"跳暗","调暗"},
    {"平幕","屏幕"},
    // 首页/主页
    {"守业","首页"}, {"首业","首页"}, {"朱页","主页"},
    // 智能聊天开关
    {"聊填","聊天"}, {"连天","聊天"},
    {"智嫩","智能"}, {"只嫩","智能"},
    {"关毕","关闭"}, {"关比","关闭"},
    {NULL,NULL}
};
// 原地替换 text 中所有命中词条（wrong→right）。wrong 在口语中罕见，故不做整句改写。
// ⚠️ cap 必须传【目标缓冲区的真实容量】：旧实现把 320 写死传给 strlcpy，一旦调用方传入
//    更小的 buffer（例如 ≤256 字节的整句副本）就会越界写。现在改为由调用方显式给出容量。
static void apply_phonetic_fix(char* text, size_t cap) {
    if (!text || !*text || cap < 2) return;
    char tmp[320];
    for (int i = 0; PHONETIC_FIX[i].wrong; i++) {
        const char* wrong = PHONETIC_FIX[i].wrong;
        const char* right = PHONETIC_FIX[i].right;
        if (!strstr(text, wrong)) continue;
        char* out = tmp; *out = 0;
        const char* p = text;
        size_t wl = strlen(wrong), rl = strlen(right);
        while (*p) {
            if ((size_t)(out - tmp) + rl + 1 >= sizeof(tmp)) break;   // 防 tmp 越界
            if (strncmp(p, wrong, wl) == 0) {
                memcpy(out, right, rl); out += rl; p += wl;
            } else {
                *out++ = *p++;
            }
        }
        *out = 0;
        strlcpy(text, tmp, cap);
    }
}
// ==================== 命令执行 ====================
// ★ 2026-10-14j：标记"本次 do_cmd 是否发生在明确的语音交互上下文"（唤醒后 / 指令模式内）。
//   用户反复反馈"说完没反应"——除了真正的失败，另一类原因是 ASR 文本没匹配上任何指令，
//   而旧代码在未匹配时【纯静默】。在明确交互上下文里播报"没听清"能让用户立刻知道该怎么办；
//   隐式查询路径不标记（环境噪声偶尔会命中查询词，出声反而扰人）。
static bool g_cmd_ctx_spoken = false;
static void do_cmd(const char* text) {
    // 唤醒词提取：支持别名且不再要求句首（ASR 可能把“炬航助手”误听成“巨航/具航/聚航/炬行助手”或夹带杂音）
    const char* w = find_wake(text);
    const char* src = text;
    if (w) {
        const char* p = strstr(text, w);          // w 是字面量常量，须用 strstr 定位在 text 中的实际位置
        src = p ? p + strlen(w) : text;           // strlen(w) 取到字面量真实长度，正确跳过唤醒词
        while (*src==' '||*src=='，'||*src=='、'||*src==','||*src=='\t'||*src=='\r'||*src=='\n') src++;
        if (!*src) src = text;   // 唤醒词后无内容（如只喊了“炬航助手”）→ 退回整句（通常无匹配）
    }
    if (!*src || *src==0xFF) return;
    // 同音/近音纠错：百度 8kHz ASR 在风扇噪声下常把指令词听成同音字（如“温度”→“温渡”、“心率”→“新绿”），
    // 在命令解析前先做保守归一化——仅在命中已知误识词条时替换，不改写整句，最大程度保留原意。
    char cmd[320];
    strlcpy(cmd, src, sizeof(cmd));
    char raw_snap[320];
    strlcpy(raw_snap, cmd, sizeof(raw_snap));
    apply_phonetic_fix(cmd, sizeof(cmd));
    if (strcmp(raw_snap, cmd) != 0)
        Serial.printf("[语音] 同音纠错: \"%s\" → \"%s\"\n", raw_snap, cmd);
    bool aiEn = false;
    // 灯控：必须同时出现“灯”和明确开/关动词，避免“放电灯的电”这类含“灯”字但
    // 并非指令的陈述句误触。兼容语序：开灯/亮灯/把灯打开/打开灯/灯打开/点亮灯/
    // 关灯/把灯关掉/关掉灯…；仅有“灯”而无动词(开/亮/点/关/闭/灭/熄)则不当作灯控，
    // 落到后面的其它分支/忽略，绝不默认开灯。
    const char* pLight = strstr(cmd,"灯");
    bool hasOn  = (strstr(cmd,"开")||strstr(cmd,"亮")||strstr(cmd,"点"))  != NULL;
    bool hasOff = (strstr(cmd,"关")||strstr(cmd,"闭")||strstr(cmd,"灭")||strstr(cmd,"熄")) != NULL;
    if (pLight && (hasOn || hasOff)) {
        // ★ 2026-10-14 修复：语音改灯后必须【同步 Screen2 的灯开关 ui_Switch1】。
        //   此前只调 led_set_r()/led_off()，屏幕上的"灯开关"纹丝不动 ⇒ 用户看到的是
        //   "完全没反应"（其实 WS2812 已经亮了）。手动拨开关走 on_switch1_changed 会同步 LED，
        //   但反向（语音→UI）此前完全没做，属单向同步 bug。
        //   安全性：do_cmd() 由 voice_recognizer_task() 在 loop()(=core1) 调用，碰 LVGL 合规；
        //   lv_obj_add_state/clear_state 只发 LV_EVENT_STATE_CHANGED，不会触发
        //   on_switch1_changed（它只认 LV_EVENT_VALUE_CHANGED），故不会递归。
        // ★ 2026-10-14j：补日志。此前本分支【一行打印都没有】，语音开/关灯无论成功失败，
        //   串口都是静的 ⇒ 用户报"没反应"时完全无法区分"没进这个分支"还是"进了但没生效"。
        if (hasOff && !hasOn) {
            Serial.printf("[语音] 指令=关灯 pLight=1 hasOn=0 hasOff=1 → led_off()，ui_Switch1=%s\n",
                          ui_Switch1 ? "清 CHECKED" : "NULL(该屏未创建)");
            led_off();
            if (ui_Switch1) lv_obj_clear_state(ui_Switch1, LV_STATE_CHECKED);
            tts_speak("灯已关闭");
        } else {
            Serial.printf("[语音] 指令=开灯 pLight=1 hasOn=%d hasOff=%d → led_set_r(0,255,0)，ui_Switch1=%s\n",
                          hasOn?1:0, hasOff?1:0, ui_Switch1 ? "加 CHECKED" : "NULL(该屏未创建)");
            led_set_r(0,255,0);
            if (ui_Switch1) lv_obj_add_state(ui_Switch1, LV_STATE_CHECKED);
            tts_speak("灯已打开");
        }
    } else if (strstr(cmd,"求救")||strstr(cmd,"救命")||strstr(cmd,"紧急")) {
        led_set_r(255,0,0); tts_speak("求救信号已发出");
    } else if (parse_ai_toggle(cmd,&aiEn)) {
        // 语音打开/关闭智能AI聊天（等价手动拨动 screen7 的 switch2）
        if (aiEn) {
            _ui_screen_change(&ui_Screen7, LV_SCR_LOAD_ANIM_FADE_ON, 500, 0, &ui_Screen7_screen_init);
            ai_chat_set_enabled(true);
            tts_speak("已打开智能聊天");
        } else {
            ai_chat_set_enabled(false);
            tts_speak("已关闭智能聊天");
        }
    } else if (strstr(cmd,"天气")||strstr(cmd,"气温")||strstr(cmd,"天气预报")) {
        // 按“问了哪天就答哪天”：分别检测日期关键词，只播报命中的日期
        bool askToday    = strstr(cmd,"今天")!=NULL;
        bool askTomorrow = strstr(cmd,"明天")!=NULL;
        bool askAfter    = strstr(cmd,"后天")!=NULL;
        if (!askToday && !askTomorrow && !askAfter)
            askToday = true;   // 裸“天气/气温/天气预报”默认报今天
        char tts[256]; int p=0; tts[0]=0;
        if (askToday)    p += snprintf(tts+p,sizeof(tts)-p,"今天%s,温度%s到%s度,",
                            g_weatherData.todayText,g_weatherData.todayLow,g_weatherData.todayHigh);
        if (askTomorrow) p += snprintf(tts+p,sizeof(tts)-p,"明天%s,温度%s到%s度,",
                            g_weatherData.tomorrowText,g_weatherData.tomorrowLow,g_weatherData.tomorrowHigh);
        if (askAfter)    p += snprintf(tts+p,sizeof(tts)-p,"后天%s,温度%s到%s度,",
                            g_weatherData.afterText,g_weatherData.afterLow,g_weatherData.afterHigh);
        if (p>0 && tts[p-1]==',') tts[p-1]=0;   // 去掉末尾逗号
        _ui_screen_change(&ui_Screen1,LV_SCR_LOAD_ANIM_FADE_ON,500,0,&ui_Screen1_screen_init);
        tts_speak(tts);
    } else if (strstr(cmd,"时间")||strstr(cmd,"几点")||strstr(cmd,"什么时候")) {
        time_t raw=get_epoch_time();
        struct tm* ti=localtime(&raw);
        char tts[60];
        snprintf(tts,sizeof(tts),"现在是%d点%d分",ti->tm_hour,ti->tm_min);
        tts_speak(tts);
    } else if (strstr(cmd,"温度")||strstr(cmd,"湿度")||strstr(cmd,"几度")||strstr(cmd,"温室")||strstr(cmd,"多少度")||strstr(cmd,"潮")) {
        char tts[80];
        snprintf(tts,sizeof(tts),"当前温度%.1f度,湿度百分之%.1f",dht_temp,dht_humi);
        tts_speak(tts);
    } else if (strstr(cmd,"方向")||strstr(cmd,"指南针")||strstr(cmd,"罗盘")||strstr(cmd,"朝向")||
               strstr(cmd,"方位")||strstr(cmd,"朝哪")||strstr(cmd,"面向")||strstr(cmd,"罗经")) {
        // ★ 2026-10-20：先判罗盘是否在线。QMC5883L 无应答时 azimuth 恒为 0、dirBuf 恒为 "N"，
        //   旧实现会一本正经地播报"当前朝向正北,方位角0度"——比没反应更误导。
        if (!qmc_available()) {
            Serial.println("[语音] 指令=查朝向，但罗盘未检测到(0x0D 无应答)");
            tts_speak("未检测到电子罗盘，请检查罗盘模块接线");
        } else {
            qmc_read();   // 刷新最新方位角/方向
            _ui_screen_change(&ui_Screen4,LV_SCR_LOAD_ANIM_FADE_ON,500,0,&ui_Screen4_screen_init);
            refresh_compass_ui();   // 切屏后立即刷新方向文字/角度/箭头图
            char tts[80];
            Serial.printf("[语音] 指令=查朝向 → 方位角=%d dir=%s\n", azimuth, dirBuf);
            snprintf(tts,sizeof(tts),"当前朝向%s,方位角%d度",dir_to_cn(dirBuf),azimuth);
            tts_speak(tts);
        }
    } else if (strstr(cmd,"位置")||strstr(cmd,"定位")||strstr(cmd,"经纬度")||strstr(cmd,"我在哪")||strstr(cmd,"我的位置")) {
        // GPS 已恢复：有定位优先念高德逆地理编码地址，否则退回裸坐标
        if (gps_has_fix()) {
            char tts[200];
            if (g_gps_addr[0])
                snprintf(tts, sizeof(tts), "您当前位于%s", g_gps_addr);
            else
                snprintf(tts, sizeof(tts), "纬度%.5f, 经度%.5f", g_gps_lat, g_gps_lng);
            tts_speak(tts);
        } else {
            tts_speak("尚未定位，请把设备移到室外空旷处");
        }
    } else if (strstr(cmd,"血氧")||strstr(cmd,"心率")) {
        // ★ 2026-10-14j：补日志（同灯控分支，此前无任何打印）。
        Serial.printf("[语音] 指令=查心率血氧 → 切 Screen3，当前 heart=%d spo2=%d\n",
                      (int)heart_data, (int)spo2_data);
        _ui_screen_change(&ui_Screen3,LV_SCR_LOAD_ANIM_FADE_ON,500,0,&ui_Screen3_screen_init);
        char tts[256];
        if (heart_data==0 || spo2_data==0) {
            // 0 表示未放手指或尚未收敛（与屏幕显示“--”一致）
            snprintf(tts,sizeof(tts),"尚未检测到手指，请把手指贴合传感器后再问一次");
        } else {
            // 健康警告：心率正常静息约 60~100；血氧正常 ≥95%
            char warn[160]; warn[0]=0;
            if (heart_data < 50)
                strcat(warn, "，请注意，心率偏低，建议静坐休息后复测");
            else if (heart_data > 120)
                strcat(warn, "，请注意，心率偏高，请适当休息");
            if (spo2_data < 90)
                strcat(warn, "，血氧明显偏低，建议尽快就医");
            else if (spo2_data < 95)
                strcat(warn, "，血氧略偏低，请多加关注");
            snprintf(tts,sizeof(tts),"您当前心率为每分钟%d次，血氧百分之%d%s",
                     heart_data,spo2_data,warn);
        }
        tts_speak(tts);
    } else if (strstr(cmd,"亮度") || strstr(cmd,"背光") || strstr(cmd,"调亮") ||
               strstr(cmd,"调暗") || strstr(cmd,"调高") || strstr(cmd,"调低") ||
               strstr(cmd,"最亮") || strstr(cmd,"最暗") || strstr(cmd,"百分") ||
               (strstr(cmd,"屏幕") && (strstr(cmd,"亮")||strstr(cmd,"暗")||strstr(cmd,"光")||strstr(cmd,"调")))) {
        // 语音调节屏幕亮度
        int cur = getBrightnessPercent();
        int target = -1;   // -1 表示未指定绝对百分比
        // 1) 绝对百分比：“百分之X”（支持阿拉伯数字，或中文“百”=100）
        const char* pct = strstr(cmd, "百分");
        if (pct) {
            const char* num = pct + strlen("百分");
            int val = -1;
            if (sscanf(num, "%d", &val) == 1) target = val;
            else if (strstr(num, "百"))       target = 100;   // “百分之百”
        }
        // 2) 极端值关键词
        bool toMax = strstr(cmd,"最亮")||strstr(cmd,"最大")||strstr(cmd,"最高");
        bool toMin = strstr(cmd,"最暗")||strstr(cmd,"最小")||strstr(cmd,"最低");
        int newVal = -1;
        if (target >= 0) {
            newVal = target;                       // 具体百分比
        } else if (toMax) {
            newVal = 100;                          // 最亮
        } else if (toMin) {
            newVal = 0;                            // 最暗
        } else {
            // 3) 方向词升/降一档（每档 20%）
            bool up = strstr(cmd,"调高")||strstr(cmd,"调亮")||strstr(cmd,"亮一点")||
                      strstr(cmd,"更亮")||strstr(cmd,"升高")||strstr(cmd,"亮些")||
                      strstr(cmd,"太亮")||strstr(cmd,"亮起来");
            bool down = strstr(cmd,"调低")||strstr(cmd,"调暗")||strstr(cmd,"暗一点")||
                        strstr(cmd,"更暗")||strstr(cmd,"降低")||strstr(cmd,"暗些")||
                        strstr(cmd,"太暗")||strstr(cmd,"暗下来");
            if (up && !down)       newVal = cur + 20;
            else if (down && !up)  newVal = cur - 20;
            else                   newVal = -1;     // 仅询问，不改动
        }
        if (newVal >= 0) {
            if (newVal < 0)   newVal = 0;
            if (newVal > 100) newVal = 100;
            setBrightnessPercent(newVal); saveBrightness();
            if (ui_Slider3) lv_slider_set_value(ui_Slider3, newVal, LV_ANIM_OFF);
            char tts[64]; snprintf(tts,sizeof(tts),"屏幕亮度已设为百分之%d",newVal); tts_speak(tts);
        } else {
            char tts[64]; snprintf(tts,sizeof(tts),"当前屏幕亮度为百分之%d",cur); tts_speak(tts);
        }
    } else if (strstr(cmd,"首页")||strstr(cmd,"主页")) {
        _ui_screen_change(&ui_Screen2,LV_SCR_LOAD_ANIM_FADE_ON,500,0,&ui_Screen2_screen_init);
        tts_speak("已回到首页");
    } else {
        // 未匹配到指令：★ 2026-10-14j 起，在明确交互上下文里给一句提示，不再纯静默。
        // （旧注释担心"与唤醒播报形成死循环"——不会：唤醒后无后续指令走的是另一分支
        //   （cmd_buf 为空 → 播报"我在"），不会到这里；本分支只在"有指令文本但没匹配上"时进入。）
        Serial.printf("[语音] 指令未匹配(无操作): \"%s\"\n", cmd);
        if (g_cmd_ctx_spoken) tts_speak("没听清，请再说一遍");
    }
}
// 跨核网络锁守卫：构造取锁、析构放锁。
// ★★ 2026-10-14j 修复（"说完没反应"的直接真因）★★
//   实测（wb_cmd_diag2.txt）：录音成功，但 asr_upload() 连第一行日志都没打出来就被
//   `ASR 看门狗超时(12001ms)` 强杀 ⇒ 说明它卡在本守卫的取锁上（旧超时 25s > 看门狗 12s），
//   而当时内部堆只有 24~36KB，本来也过不了 70KB 门槛 ⇒ 每次识别都"白等 12 秒被杀"。
//   更致命：`vTaskDelete` 强杀【不会展开任务栈】⇒ 本结构体析构不执行 ⇒ 信号量永不再 Give
//   ⇒ 网络锁被永久吞掉，此后每次语音必然卡满看门狗，直到重启设备。
//   两处修复：① 取锁超时 25000 → 3000（语音是交互操作，等 25s 毫无意义）；
//             ② 记录"ASR 是否正持有锁"，供看门狗强杀时补还（见 S_UPLOAD）。
static volatile bool g_asr_holds_netlock = false;
struct NetLock {
    SemaphoreHandle_t h;
    NetLock() : h(g_netMutex) {
        // 超时 3s（> 最慢的单次 TLS 建连间隙，< 看门狗 12s）：取不到就由调用方放弃本次识别。
        if (h && xSemaphoreTake(h, pdMS_TO_TICKS(3000)) != pdPASS) { h = NULL; return; }
        if (h) g_asr_holds_netlock = true;
    }
    ~NetLock() { if (h) { g_asr_holds_netlock = false; xSemaphoreGive(h); } }
};
// ==================== 百度 ASR ====================
static bool asr_upload() {
    // ★★ 2026-10-14j 根因修复：堆门槛必须在【取网络锁之前】★★
    //   旧顺序是「先取锁（超时 25s）→ 再判堆」，而当时堆只有 24~36KB ⇒ 每次都卡在锁上，
    //   12s 被看门狗强杀，连 "[堆] ASR TLS前" 这行日志都来不及打（这是定位时最大的障碍）。
    //   新顺序：① 先判堆（不足立即返回：不碰锁、不给看门狗强杀机会）
    //           ② 再取锁（3s 取不到即放弃）
    //           ③ 最后才做 TLS
    // TLS 前堆水位监控：确认 ASR 握手前 DRAM 余量（定位 SSL -32512 / TCP-TLS 被中止）
    Serial.printf("[堆] ASR 前 heap=%u internal=%u maxblk=%u\n",
                  (unsigned)ESP.getFreeHeap(),
                  (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                  (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
    // 内存门槛自愈：堆过低时放弃本次 ASR（而非硬闯 TLS 触发 SHA/bignum OOM → PANIC）。
    // 语音识别偶发失败可重试，但 TLS OOM 会直接重启设备，得不偿失。
    if (ESP.getFreeHeap() < ASR_HEAP_MIN) {
        // ★★ 2026-10-20：先别急着判"设备没内存"★★
        //   导航轮询（poll_navigation / poll_commands）每 3 秒各开一次 TLS，握手的 30~50KB
        //   是在 g_netMutex 保护下【临时】占用的。而 ASR 的堆检查发生在取锁【之前】，
        //   看到的常常是"别人正在握手"的瞬时低水位 ⇒ 误报"设备内存不足"，且会连说 30s 一次。
        //   这里先试着拿一次网络锁（最多 3s）：能拿到就说明并发 TLS 已收尾，
        //   再等 150ms 让 mbedTLS 的 free 落账，然后重判一次；确实还低才放弃。
        {
            // 只等 1.5s（不用 NetLock 的 3s）：本函数外面还有 12s ASR 看门狗，
            // 这里多等一会儿就会把后面的握手时间挤掉。
            if (g_netMutex && xSemaphoreTake(g_netMutex, pdMS_TO_TICKS(1500)) == pdPASS) {
                xSemaphoreGive(g_netMutex);   // 立刻归还，仅用于"确认并发 TLS 已结束"
            }
        }
        delay(150);
        if (ESP.getFreeHeap() < ASR_HEAP_MIN) {
            Serial.printf("[语音] ASR 放弃：heap 过低(%u < %uKB, internal=%u maxblk=%u)，防 TLS OOM 重启\n",
                          (unsigned)ESP.getFreeHeap(), (unsigned)(ASR_HEAP_MIN / 1024),
                          (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                          (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
            g_asr_lowmem = true;   // 让 core1 明确播报原因，避免用户只见"没反应"
            return false;
        }
        Serial.printf("[语音] 等并发 TLS 收尾后 heap 回升到 %u，继续识别\n", (unsigned)ESP.getFreeHeap());
    }
    NetLock _lock;   // 与 AI 任务(core0)的 DeepSeek TLS 串行化，避免跨核并发挤爆共享堆
    if (!_lock.h) {
        // ★ 旧实现取锁超时后 fail-open（继续裸奔做 TLS）。在仅剩几十 KB 堆时并发握手必 OOM 重启，
        //   故改为 fail-closed：明确放弃本次识别并记日志，用户重说一次即可。
        Serial.println("[语音] ASR 放弃：网络锁忙(其他 TLS 占用中 >3s)，稍后再说一次");
        return false;
    }
    if (!g_token[0]||millis()>g_token_expire) { if(!get_token()) { Serial.println("[语音] Token 获取失败，跳过本次识别"); return false; } }
    if (WiFi.status()!=WL_CONNECTED) { Serial.println("[语音] ASR 放弃：WiFi 未连接"); return false; }
    WiFiClientSecure s; s.setInsecure();
    s.setTimeout(8000);            // 读写超时兜底（读响应循环另有 12s 上限）
    s.setHandshakeTimeout(8000);  // TLS 握手超时，防止半开连接导致 voice 任务永久卡死
    // DNS 预解析为 IP：避免 connect() 内部同步 DNS 在 fd/网络紧张时永久阻塞，
    // 把"卡死"变成"快速失败→return false→回到 S_IDLE 继续监听"。
    IPAddress ip;
    if (!WiFi.hostByName("vop.baidu.com", ip) || ip == IPAddress(0,0,0,0)) {
        Serial.println("[语音] ASR 放弃：DNS 无法解析 vop.baidu.com（检查路由器/外网）");
        return false;
    }
    if (!s.connect(ip, 443)) {
        Serial.printf("[语音] ASR 连接失败：TCP/TLS 被中止（多为 fd 耗尽或网络策略拦截），目标 %s\n", ip.toString().c_str());
        s.stop();   // 关键：连接失败也必须回收 socket，否则 fd 泄漏最终耗尽句柄
        return false;
    }
    char pre[512]; int plen=snprintf(pre,sizeof(pre),
        "{\"format\":\"pcm\",\"rate\":%d,\"channel\":1,\"dev_pid\":1537,\"cuid\":\"%s\",\"token\":\"%s\",\"lan\":\"zh\",\"speech\":\"",
        VREC_RATE,g_cuid,g_token);
    char suf[64]; int slen=snprintf(suf,sizeof(suf),"\",\"len\":%d}",g_bytes);
    size_t b64len=((g_bytes+2)/3)*4;
    size_t clen=plen+b64len+slen;
    s.printf("POST /server_api HTTP/1.1\r\nHost: vop.baidu.com\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: %u\r\n\r\n",(unsigned)clen);
    s.print(pre);
    bool sentOk = b64_post(s,g_buf,g_bytes);   // 记录音频写入是否完整（TLS 中断时返回 false）
    s.print(suf);
    // ★ 先摘指针、再 free：本函数跑在独立 asr_up 任务里，而 core1 的看门狗会在超时时
    //   vTaskDelete 本任务并"兜底 free(g_buf)"。若在 free 与置 NULL 之间被杀，看门狗会
    //   二次 free 同一块 → CORRUPT HEAP(双重释放，PSRAM) → PANIC 重启。
    //   把置 NULL 提到 free 之前，最坏情况从"双重释放崩溃"降级为"极小概率 64KB 泄漏"。
    if (g_buf) { uint8_t* p = g_buf; g_buf = NULL; free(p); }   // 音频已发完，立即腾出 64KB 给 TLS 收包/后续 AI 握手
    String body; unsigned long to=millis()+12000; bool closed=false;
    while (millis()<to) { while(s.available()){body+=(char)s.read();to=millis()+3000;} if(!s.connected()&&!s.available()){closed=true;break;} delay(20); }
    bool timedOut = (millis()>=to) && !closed;
    s.stop();
    int js=body.indexOf('{');
    if (js<0) {
        Serial.printf("[语音] ASR 响应无JSON: sendOk=%d len=%u closed=%d timeout=%d head=%.140s\n",
                      sentOk, (unsigned)body.length(), closed, timedOut, body.c_str());
        return false;
    }
    JsonDocument d; deserializeJson(d,body.substring(js));
    int en=d["err_no"]|-1;
    if (en==110||en==111) { g_token[0]=0; return false; }
    if (en!=0) { Serial.printf("[语音] ASR 错误 err_no=%d\n", en); return false; }
    JsonArray r=d["result"].as<JsonArray>();
    if (!r.size()) { g_text[0]=0; Serial.println("[语音] 识别结果为空"); return true; }
    const char* t=r[0].as<const char*>();
    if (t) strlcpy(g_text,t,sizeof(g_text)); else g_text[0]=0;
    Serial.printf("[语音] 识别结果: %s\n", g_text);
    return true;
}
// 1 极点高通滤波：y[n]=a*(y[n-1]+x[n]-x[n-1])，切除直流与低频风扇/气流隆隆声。
// 人声(>~400Hz)几乎无损通过，低频噪声(风扇)被大幅衰减，从而改善信噪比、避免削波。
static int16_t hp_filter(int16_t x) {
    int32_t out = (int32_t)(HP_COEF * ((float)g_hp_out + (float)x - (float)g_hp_in));
    g_hp_in = x;
    g_hp_out = out;
    return (int16_t)out;
}
static void hp_reset(void) { g_hp_in = 0; g_hp_out = 0; }
// ==================== 录音（I2S 读取） ====================
// 返回本次实际写入的采样数（0 表示无数据）；同时算出本帧“去直流后的交流 RMS”存入 g_chunk_rms，
// 供 S_RECORD 做句末静音检测。写入 g_buf 的数据保持原始（整体去直流在 S_RECORD 末尾统一做）。
static int record_chunk() {
    int32_t raw[VAD_CHUNK];
    size_t br=0;
    i2s_read(I2S_NUM_1,raw,sizeof(raw),&br,0);
    if (br<sizeof(raw)/2) { g_chunk_rms=0; return 0; }
    size_t n=br/sizeof(int32_t);
    int16_t* dst=(int16_t*)(g_buf+g_bytes);
    int max_n=(VREC_BUF_SIZE-g_bytes)/sizeof(int16_t);
    // INMP441 24bit 左对齐在 32bit 槽 [31:8]；先 >>MIC_SHIFT 得到 16bit 样本，再过 1 极点高通滤波
    // （高通切除低频风扇噪声/直流，写回的是滤波后样本，RMS 也基于滤波后信号计算）
    int out=0;
    double ss=0;
    for (size_t i=0;i<n&&out<max_n;i++) {
        int16_t s = hp_filter((int16_t)(raw[i]>>MIC_SHIFT));
        ss += (double)s*s;
        dst[out++] = s;
    }
    g_bytes+=out*sizeof(int16_t);
    g_chunk_rms = (out>0)? (float)sqrtf(ss/out) : 0.0f;
    // 累计帧能量包络（录音结束时的“稳态噪声”判定用）
    g_env_sum += g_chunk_rms; g_env_cnt++;
    if (g_chunk_rms > g_env_max) g_env_max = g_chunk_rms;
    if (g_chunk_rms > ENV_ACTIVE_FLOOR) g_env_active++;
    return out;
}
// ==================== 对外 API ====================
void voice_recognizer_init() {
    // ★ 版本横幅（2026-10-14 新增）：用于从串口日志【一眼确认板上跑的到底是哪一版固件】。
    //   此前多次出现“改了没生效”的误判，根因就是无法从日志区分新旧构建。以后先看这一行。
    Serial.println("[语音] ===== VoiceRecognizer 版本 " VREC_BUILD_VER " =====");
    Serial.printf("[语音] 参数 MIC_SHIFT=%d HP_COEF=%.3f VAD_THRESHOLD=%d MIN_PEAK=%d PREROLL=%dms ENDPOINT_SILENCE=%dms TTS冷却=%dms\n",
                  (int)MIC_SHIFT, (double)HP_COEF, (int)VAD_THRESHOLD, (int)MIN_SPEECH_PEAK,
                  (int)PREROLL_MS, (int)ENDPOINT_SILENCE_MS, (int)TTS_COOLDOWN_MS);
    { int nw=0; for (const char** p=WAKE_WORDS; *p; p++) nw++;
      Serial.printf("[语音] 唤醒词别名 %d 条（炬航助手系列 + 大狗系列并集）\n", nw); }
    g_buf=alloc_buf(VREC_BUF_SIZE);
    // ★ 2026-10-14k：预滚缓冲改到 PSRAM（省 8KB 内部 DRAM，直接让给 ASR/遥测的 TLS 握手）
    g_pre=(int16_t*)psram_alloc(PREROLL_SAMPLES*sizeof(int16_t));
    if (g_pre) memset(g_pre,0,PREROLL_SAMPLES*sizeof(int16_t));
    Serial.printf("[语音] 预滚缓冲 %u 字节 @%p，g_buf %u 字节 @%p（0x3C 开头=PSRAM）\n",
                  (unsigned)(PREROLL_SAMPLES*sizeof(int16_t)), (void*)g_pre,
                  (unsigned)VREC_BUF_SIZE, (void*)g_buf);
    i2s_config_t c={
        .mode=(i2s_mode_t)(I2S_MODE_MASTER|I2S_MODE_RX),
        .sample_rate=VREC_RATE,
        .bits_per_sample=I2S_BITS_PER_SAMPLE_32BIT,
        .channel_format=I2S_CHANNEL_FMT_ONLY_LEFT,  // INMP441 L/R=GND → 左声道
        .communication_format=I2S_COMM_FORMAT_STAND_I2S,
        .intr_alloc_flags=ESP_INTR_FLAG_LEVEL1,
        .dma_buf_count=8,.dma_buf_len=512,
        .use_apll=true,        // APLL 提供精准 16kHz 时钟，避免采样率偏差导致 ASR 失敗
    };
    i2s_pin_config_t p={.bck_io_num=VREC_BCLK,.ws_io_num=VREC_WS,.data_out_num=I2S_PIN_NO_CHANGE,.data_in_num=VREC_SD};
    if (i2s_driver_install(I2S_NUM_1,&c,0,NULL)!=ESP_OK||i2s_set_pin(I2S_NUM_1,&p)!=ESP_OK) {
         return;
    }
    i2s_zero_dma_buffer(I2S_NUM_1);
    uint8_t m[6]; WiFi.macAddress(m);
    snprintf(g_cuid,sizeof(g_cuid),"ESP32-%02X%02X%02X",m[3],m[4],m[5]);
}
void voice_recognizer_task() {
    // ★ 语音交互期间保持 CPU 全速（power_mgr 的降频只看"触摸"，而语音全程不摸屏幕）：
    //   录音/ASR/AI/TTS 都是 TLS 握手与音频运算的重活，被降到 80MHz 会让响应明显变慢。
    //   状态机一旦离开 IDLE 即视为"语音进行中"，每轮续期；回到 IDLE 后自然停止续期。
    if (g_st != S_IDLE) power_mgr_cpu_hold(8000);
    // ★ 2026-10-14i：录音/上传期间同时上报"用户活跃"。
    //   否则省电状态机只认触摸，会把语音当闲置 —— 实测（wb_voice11）"开始录音"后不到 4 秒
    //   就打印 `[PWR] 超时息屏（背光关闭）`，用户对着黑屏说话、看不到灯开关/识别反馈，
    //   主观感受就是"什么反应都没有"。语音交互是明确的用户意图，理应给视觉反馈并保 CPU。
    //   （power_mgr_touch() 幂等：仅在息屏时才恢复亮度并打印，每 tick 调用无额外开销。）
    if (g_st == S_RECORD || g_st == S_UPLOAD) power_mgr_touch();
    // ===== 指令模式超时检测：每次进入都检查，避免静默后命令模式卡死（唤醒词形同虚设）=====
    if (g_cmd_mode && millis() > g_cmd_timeout) {
        g_cmd_mode = false;
    }
    // ===== TTS 防回授：播报中或冷却期内，清空 DMA 不录音，避免喇叭声被自己拾取 =====
    //   ★ 2026-10-14：冷却改为【从播放真正结束那一刻起算】，而不是从 tts_speak() 调用时刻起算。
    //   旧行为下，唤醒后播“我在”（仅约 0.6s）却让麦克风哑满 2s，用户紧接着说指令会被整句吞掉。
    //   现在：播放中由 audio.isRunning() 兜底，播放结束后只需覆盖喇叭余音（TTS_COOLDOWN_MS）。
    bool tts_playing = audio.isRunning();
    if (g_tts_was_playing && !tts_playing) g_tts_cooldown = millis() + TTS_COOLDOWN_MS;
    g_tts_was_playing = tts_playing;
    if (tts_playing || millis() < g_tts_cooldown) {
        i2s_zero_dma_buffer(I2S_NUM_1);
        g_vad_cnt = 0;
        return;
    }
    switch (g_st) {
    case S_IDLE: {
        // 仍有被遗弃的 ASR 上传任务在跑(持有 g_buf)：先别录音，等它自行退出释放缓冲，避免并发写同一块内存
        if (g_asr_pending) {
            if (g_asr_done) { g_asr_pending=false; Serial.println("[语音] 遗弃的上传任务已退出，缓冲已释放，恢复监听"); }
            else { delay(20); break; }
        }
        // VAD 检测
        int32_t raw[VAD_CHUNK];
        size_t br=0;
        if (i2s_read(I2S_NUM_1,raw,sizeof(raw),&br,0)!=ESP_OK||br<sizeof(raw)/2) break;
        size_t n=br/sizeof(int32_t);
        // 用高通滤波(去直流+去低频噪声)后的信号算 RMS，避免风扇低频能量抬高 RMS 误触发 VAD
        double sum=0; int cnt=0; int pk=0;
        for (size_t i=0;i<n;i++) {
            int16_t s = hp_filter((int16_t)(raw[i]>>MIC_SHIFT));
            if (g_pre) { g_pre[g_pre_w] = s; g_pre_w = (g_pre_w + 1) % PREROLL_SAMPLES; }  // ★预滚(PSRAM)
            int a = abs((int)s); if (a>pk) pk=a;
            sum += (double)s*s; cnt++;
        }
        if (!cnt) break;
        float rms=sqrtf(sum/cnt);
        // ★ 取证诊断（纯打印，不影响任何判定）：待机态每 2 秒报一次麦克风电平。
        //   S_IDLE 原本完全静默，导致"没说话"与"MIC 无信号"无法区分。
        //   正常情况下环境底噪 rms 应有几十~几百；对着 MIC 说话 rms 应上百、pk 上千。
        {
            // ★ 底噪 EMA：仅在【未触发 VAD】的帧上跟随，避免被说话抬高。
            //   用途：烧录后一眼看出"底噪 EMA"与"说话 rms"各是多少，即可精确标定 VAD_THRESHOLD，
            //   不必再靠估算（历史上多次凭理论电平估算都踩坑）。
            static float s_noise_ema = 0;
            if (rms <= (float)VAD_THRESHOLD) s_noise_ema = s_noise_ema*0.85f + rms*0.15f;
            static uint32_t s_dbg_ms = 0;
            if ((uint32_t)(millis() - s_dbg_ms) >= 2000) {
                s_dbg_ms = millis();
                Serial.printf("[语音] 待机MIC rms=%.0f pk=%d 底噪EMA=%.0f 阈值=%d vadcnt=%d\n",
                              rms, pk, s_noise_ema, VAD_THRESHOLD, g_vad_cnt);
            }
        }
        if (rms>VAD_THRESHOLD) {
            g_vad_cnt++;
            if (g_vad_cnt>=VAD_FRAMES) {
                if (!wifi_is_connected()) break;
                if (!g_buf) { g_buf=alloc_buf(VREC_BUF_SIZE); if(!g_buf)break; }
                // ★ 预滚：把环形缓冲按时间顺序垫到 g_buf 开头，补回 VAD 判定期间被吞掉的首字。
                //   g_pre 为 NULL（PSRAM+内部 RAM 双失败）时退化为"无预滚"，不影响录音本身。
                {
                    int16_t* dst=(int16_t*)g_buf;
                    size_t pre_n = g_pre ? (size_t)PREROLL_SAMPLES : 0;
                    for (size_t i=0;i<pre_n;i++)
                        dst[i]=g_pre[(g_pre_w+i)%PREROLL_SAMPLES];
                    g_bytes=pre_n*sizeof(int16_t);
                }
                g_t0=millis()-(g_pre?PREROLL_MS:0);// 预滚也算进时长，4s 上限时 g_buf 正好写满
                g_vad_cnt=0;
                g_rec_spoke=false; g_rec_sil_ms=0;
                // ★ 不再 hp_reset()：预滚样本与后续样本必须共用同一滤波状态，否则接缝处跳变
                g_env_sum=0; g_env_cnt=0; g_env_max=0; g_env_active=0;
                // 打印触发时的电平，便于把"开始录音"与"待机MIC"日志关联起来（诊断用，不影响判定）
                Serial.printf("[语音] 开始录音（含预滚 %ums, 触发rms=%.0f pk=%d）\n", PREROLL_MS, rms, pk);
                g_st=S_RECORD;
            }
        } else { if(g_vad_cnt>0)g_vad_cnt--; }
        break;
    }
    case S_RECORD: {
        uint32_t elapsed = millis() - g_t0;
        // 句末/上限检测：说完(连续静音达到阈值) 或 到达硬上限(2s) 即结束并上传；否则继续录
        bool end_by_cap = (elapsed >= VREC_DURATION);
        bool end_by_sil = (g_rec_spoke && elapsed >= VREC_DURATION_MIN && g_rec_sil_ms >= ENDPOINT_SILENCE_MS);
        if (end_by_cap || end_by_sil) {
            int16_t* p=(int16_t*)g_buf;
            size_t n=g_bytes/sizeof(int16_t);
            if (n==0) {
                // ★ 2026-10-14 加日志：此前静默返回，"录音有头无尾"时完全无迹可查
                Serial.println("[语音] 丢弃：录音缓冲为空(n=0)，本次识别作废");
                g_bytes=0; g_st=S_IDLE; break;
            }
            // 1) 去直流偏置（INMP441 固有 DC offset，必须去掉，否则严重干扰识别）
            int64_t dcsum=0;
            for (size_t i=0;i<n;i++) dcsum += p[i];
            int32_t dc=(int32_t)(dcsum/(int64_t)n);
            int peak=0;
            for (size_t i=0;i<n;i++) {
                int32_t v=(int32_t)p[i]-dc;
                if (v> 32767) v= 32767;
                if (v<-32768) v=-32768;
                p[i]=(int16_t)v;
                int a=abs(v); if (a>peak) peak=a;
            }
            // 2) 静音门限：低于门限直接跳过上传（避免把底噪当人声→空识别）
            if (peak < MIN_SPEECH_PEAK) {
                // ★★ 2026-10-14：此处原为【静默丢弃】，是"说完完全没反应"的隐藏元凶 ——
                //    日志里只看到"开始录音"、看不到任何后续，无从判断。现补日志。
                Serial.printf("[语音] 丢弃：峰值过低 peak=%d < %d（判为底噪/静音，不上传ASR）录音=%ums\n",
                              peak, (int)MIN_SPEECH_PEAK, elapsed);
                g_bytes=0; g_vad_cnt=0; i2s_zero_dma_buffer(I2S_NUM_1); g_st=S_IDLE; break;
            }
            // 2.5) 稳态噪声门限（抗风扇/气流）：把录音切成 64ms 帧，算每帧 RMS 的
            // “峰值/均值”调制度 env_mod。风扇等常驻噪声几乎无起伏→env_mod 极低(<0.3)，
            // 而人声有字词间隔→env_mod 较高。整体有能量(峰值≥MIN_SPEECH_PEAK)却 env_mod
            // 极低 → 判定为稳态噪声丢弃，既不发给 ASR 占用网络，也不会把“嗯嗯嗯”当问题挤掉真语音。
            float env_mean = g_env_cnt ? g_env_sum/g_env_cnt : 0;
            float env_mod  = (g_env_max>0) ? (g_env_max - env_mean)/(g_env_max + 1.0f) : 0;
            float active_ratio = g_env_cnt ? (float)g_env_active/g_env_cnt : 0;
            if (peak >= MIN_SPEECH_PEAK && env_mod < MOD_NOISE) {
                Serial.printf("[语音] 检测到稳态噪声(疑似风扇/气流)，已丢弃 峰值=%d mod=%.2f 有声帧比=%.2f\n",
                              peak, env_mod, active_ratio);
                g_bytes=0; g_vad_cnt=0; i2s_zero_dma_buffer(I2S_NUM_1); g_st=S_IDLE; break;
            }
            // 3) 自动增益/防溢出
            //    ★ 2026-10-14i 新增防溢出分支：MIC_SHIFT=16 是【无损映射点】(|D|max→32767)，
            //      实测近讲峰值达 30959~32544（满量程 94%~99%，日志 wb_voice11）。这不是削波，
            //      但离 int16 上限 32767 只剩 0.7%，再大声一点就【回绕】(32767→-32768) ⇒ 严重失真。
            //      故仅在 peak>30000 时统一压到 26000 留余量；30000 以下完全不动，零影响。
            if (peak > 30000) {
                float g = 26000.0f / (float)peak;
                int upk = 0;
                for (size_t i=0;i<n;i++) {
                    int32_t v=(int32_t)((float)p[i]*g);
                    if (v> 32767) v= 32767;
                    if (v<-32768) v=-32768;
                    p[i]=(int16_t)v;
                    int a=abs((int)v); if (a>upk) upk=a;
                }
                Serial.printf("[语音] 防溢出衰减 x%.2f → 上传峰值=%d\n", g, upk);
            } else if (peak>50 && peak<AGC_TARGET_PEAK) {
                // 电平偏低 → 放大（最多 AGC_MAX_GAIN 倍），否则百度信噪比差、识别空
                float g=(float)AGC_TARGET_PEAK/(float)peak;
                if (g>AGC_MAX_GAIN) g=AGC_MAX_GAIN;
                int upk=0;
                for (size_t i=0;i<n;i++) {
                    int32_t v=(int32_t)((float)p[i]*g);
                    if (v> 32767) v= 32767;
                    if (v<-32768) v=-32768;
                    p[i]=(int16_t)v;
                    int a=abs((int)v); if (a>upk) upk=a;
                }
                // ★ 打印 AGC 后【实际上传峰值】：验收时看这一行即可知道百度收到的电平够不够
                //   （峰值=AGC前的原始电平；上传峰值=放大后真正发给百度的电平）。
                Serial.printf("[语音] AGC x%.1f → 上传峰值=%d\n", g, upk);
            }
            Serial.printf("[语音] 录音结束: 时长=%ums 峰值=%d%s\n", elapsed, peak,
                          (peak>50 && peak<AGC_TARGET_PEAK) ? " (已自动增益)" : "");
            g_st=S_UPLOAD;
            break;
        }
        // 录音中：一个 tick 内尽量排空 I2S DMA（最多 15ms），并累计“说完”所需的静音时长。
        // 主循环被 WiFi/渲染等占用时，单帧只读 512 样本会跟不上 16kHz 采样率，导致 DMA 溢出丢帧；
        // 批量排空可保证录满连续音频。record_chunk 内部 i2s_read 超时 0，无数据时立即退出，不空转。
        uint32_t t_rec = millis();
        do {
            int added = record_chunk();
            if (added == 0) break;
            // 句末检测：有声音→标记已说话并清零静音计时；静音且已过最短录音→累加静音时长
            if (g_chunk_rms >= VAD_THRESHOLD) {
                g_rec_spoke = true;
                g_rec_sil_ms = 0;
            } else if (g_rec_spoke && elapsed >= VREC_DURATION_MIN) {
                g_rec_sil_ms += (uint32_t)added * 1000 / VREC_RATE;
            }
        } while (g_bytes < VREC_BUF_SIZE && (millis()-t_rec < 15));
        break;
    }
    case S_UPLOAD: {
        // 首次进入：启动独立上传任务，主循环不再阻塞等待
        if (!g_asr_pending) {
            g_asr_done=false; g_asr_ok=false; g_asr_lowmem=false; g_asr_pending=true; g_asr_launch_ms=millis();
            if (pdPASS != xTaskCreate(asr_task_func, "asr_up", 10240, NULL, 3, &g_asr_task)) {
                // 任务创建失败：不再同步执行 asr_upload()（网络差时会卡死主循环、且无内存门槛保护），
                // 直接丢弃本次识别回到监听，避免把 voice 任务钉死在 S_UPLOAD 导致"喊了没反应"。
                Serial.println("[语音] 上传任务创建失败，丢弃本次识别(不同步执行，防卡死)");
                g_asr_pending=false; g_asr_task=NULL;
                g_st=S_ERR;
                break;
            }
            break;
        }
        // 轮询结果
        if (g_asr_done) {
            g_asr_pending=false;
            if (g_asr_ok) g_st=S_PROCESS;
            else {
                Serial.println("[语音] ASR 上传/请求失败");
                if (g_asr_lowmem) {
                    g_asr_lowmem = false;
                    // ★ 限频：30s 内最多提示一次。否则连续说话时会反复播报，反而更烦。
                    //   低堆下语音本就不可能成功（TLS 需要 ~40-50KB 连续块），明确告知远好于静默失败。
                    static unsigned long s_lastLowMemNotify = 0;
                    if (millis() - s_lastLowMemNotify > 30000) {
                        s_lastLowMemNotify = millis();
                        tts_speak("设备内存不足，语音暂不可用");
                    }
                }
                g_st=S_ERR;
            }
        } else if (millis()-g_asr_launch_ms > ASR_WATCHDOG_MS) {
            // 看门狗超时：遗弃的上传任务可能仍阻塞在 TLS connect/read，长期持有 64KB g_buf + TLS 缓冲。
            // 直接 vTaskDelete 强杀，回收其栈与所持有的缓冲，避免内存长期被占叠加碎片化拖垮全局堆。
            // 注意：asr_task_func 收尾会 free(g_buf)，但强杀时它未必跑到收尾，故这里兜底 free 一次。
            Serial.printf("[语音] ASR 看门狗超时(%ums)，强制回收遗弃上传任务\n", (unsigned)(millis()-g_asr_launch_ms));
            if (g_asr_task) { vTaskDelete(g_asr_task); g_asr_task=NULL; }
            // ★ 2026-10-14j：vTaskDelete 不做任务栈展开 ⇒ NetLock 析构不会执行 ⇒ 信号量永不 Give
            //   ⇒ 网络锁被永久"吞掉"，之后每次语音都必然卡满看门狗直到重启。
            //   此处按标记主动补还一次（只有 asr_upload 会置该标记，且 ASR 单实例，不会误 Give）。
            if (g_asr_holds_netlock) {
                g_asr_holds_netlock = false;
                if (g_netMutex) xSemaphoreGive(g_netMutex);
                Serial.println("[语音] 看门狗：补还 ASR 持有的网络锁（防永久泄漏）");
            }
            // 先摘指针再 free（与 asr_upload 内一致）：避免与 asr_up 任务自身的 free 撞成双重释放。
            if (g_buf) { uint8_t* p = g_buf; g_buf=NULL; free(p); }
            g_asr_pending=false; g_asr_done=false; g_asr_ok=false;
            g_st=S_ERR;
        }
        break;
    }
    case S_PROCESS: {
        if (g_text[0]) {
            bool aiEn=false;   // 供下方“聊天模式内语音关闭智能聊天”的逃生口使用
            // ★★ 2026-10-14 关键修复：在【任何判定之前】先对整句做一次同音归一化。
            //   旧实现只在 do_cmd() 内部纠错（且是剥离唤醒词之后的命令文本），于是
            //   find_wake(g_text) / is_query_intent(g_text) 拿到的是**未经纠错的原始 ASR 文本**。
            //   后果：百度一旦把“心率”听成“心绿/新绿”、“血氧”听成“学氧”，
            //   隐式查询闸门直接失配 → 整句落到最后的“未唤醒且非指令模式，忽略” → 用户侧“完全没有反应”。
            //   归一化只做已知误听词条的等长替换、不改写整句结构，对 AI 聊天的语义影响可忽略。
            char ntext[256];
            strlcpy(ntext, g_text, sizeof(ntext));
            apply_phonetic_fix(ntext, sizeof(ntext));
            if (strcmp(ntext, g_text) != 0)
                Serial.printf("[语音] 同音归一化(整句): \"%s\" → \"%s\"\n", g_text, ntext);
            // ===== AI 聊天模式：switch2 打开时，识别到的内容直接作为聊天问题 =====
            // 不再执行灯/天气等指令，避免聊天语句误触发；唤醒词会先被剥离。
            if (ai_chat_is_enabled()) {
                // 即便在 AI 聊天模式下，也允许语音“关闭智能聊天”退出，
                // 否则会被当成聊天问题发给 DeepSeek，导致关不掉。
                if (parse_ai_toggle(ntext,&aiEn) && !aiEn) {
                    ai_chat_set_enabled(false);
                    tts_speak("已关闭智能聊天");
                    g_bytes=0; g_vad_cnt=0; i2s_zero_dma_buffer(I2S_NUM_1); g_st=S_IDLE;
                    break;
                }
                char qbuf[256];
                strip_wake_word(ntext, find_wake(ntext), qbuf, sizeof(qbuf));
                if (qbuf[0] && !is_junk_question(qbuf)) {
                    Serial.printf("[AI] 聊天问题: %s\n", qbuf);
                    ai_chat_handle_question(qbuf);
                } else {
                    Serial.println("[AI] 忽略无效/噪声输入(疑似环境杂音)");
                }
                g_bytes=0; g_vad_cnt=0; i2s_zero_dma_buffer(I2S_NUM_1); g_st=S_IDLE;
                break;
            }
            // 唤醒词支持同音别名(炬航助手/巨航助手/具航助手/聚航助手/炬行助手…)且不再要求句首，
            // 规避百度 ASR 把“炬航助手”误听成“巨航/具航/聚航/炬行助手”或前后带杂音导致“未唤醒”。
            const char* w = find_wake(ntext);
            bool is_wake = (w != NULL);
            if (is_wake) {
                // 唤醒：进入/保持指令模式
                g_cmd_mode = true;
                g_cmd_timeout = millis() + CMD_TIMEOUT_MS;
                // 从整句剔除唤醒词，剩余即指令（“开灯炬航助手”→“开灯”，“炬航助手开灯”→“开灯”）
                char cmd_buf[256];
                strip_wake_word(ntext, w, cmd_buf, sizeof(cmd_buf));
                if (cmd_buf[0]) {
                    Serial.printf("[语音] 唤醒成功，提取指令: \"%s\"\n", cmd_buf);
                    g_cmd_ctx_spoken = true;     // 明确交互上下文：未匹配时允许播报提示
                    do_cmd(cmd_buf);             // “炬航助手把灯打开” 一口气说完也能执行
                    g_cmd_ctx_spoken = false;
                } else {
                    Serial.println("[语音] 仅唤醒词，无后续指令 → 播报\"我在\"并继续监听");
                    tts_speak("我在");          // 只说了唤醒词 → 播报“我在”然后开始监听
                }
                g_tts_cooldown = millis() + TTS_COOLDOWN_MS;
            } else if (g_cmd_mode) {
                // 指令模式下，直接执行，并刷新超时以便连续下指令
                Serial.printf("[语音] 指令模式执行: \"%s\"\n", ntext);
                g_cmd_ctx_spoken = true;
                do_cmd(ntext);
                g_cmd_ctx_spoken = false;
                g_cmd_timeout = millis() + CMD_TIMEOUT_MS;
                g_tts_cooldown = millis() + TTS_COOLDOWN_MS;
            } else {
                // ★★ 2026-10-17 收严唤醒：此处原为 `else if (is_query_intent(ntext) || parse_ai_toggle(ntext,&aiEn))`，
                //   既允许「未唤醒但句中有 温度/湿度/天气/心率/血氧/位置」直接 do_cmd 播报，
                //   也允许免唤醒开关智能聊天。实测后果：没喊唤醒词、只说一句“温度”就播报了
                //   （环境闲聊、电视声同样会误触发）。
                //   现改为：**任何指令都必须先喊“炬航助手”**，未唤醒一律静默忽略。
                //   副作用：语音开/关智能聊天也需带唤醒词（“炬航助手 打开智能聊天”）；
                //   聊天模式内部“关闭智能聊天”的逃生口在 ai_chat_is_enabled 分支，不受影响。
                //   （连续下指令仍免唤醒：上一条 else-if(g_cmd_mode) 是“唤醒后 CMD_TIMEOUT_MS=8 秒内”的窗口，属正常）
                Serial.printf("[语音] 未唤醒，忽略: \"%s\"\n", ntext);
            }
        } else {
            Serial.println("[语音] 识别无文本(空结果)");
        }
        g_bytes=0; g_vad_cnt=0;
        if (g_buf) { uint8_t* p = g_buf; g_buf = NULL; free(p); }   // 先摘指针再 free（防与看门狗兜底 free 竞争成双重释放）
        i2s_zero_dma_buffer(I2S_NUM_1);
        g_st=S_IDLE;
        break;
    }
    case S_ERR: {
        g_bytes=0; g_vad_cnt=0;
        if (g_buf) { uint8_t* p = g_buf; g_buf = NULL; free(p); }   // 先摘指针再 free（防与看门狗兜底 free 竞争成双重释放）
        i2s_zero_dma_buffer(I2S_NUM_1);
        g_st=S_IDLE;
        break;
    }
    }
}
