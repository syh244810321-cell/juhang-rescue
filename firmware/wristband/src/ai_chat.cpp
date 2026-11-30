#include "ai_chat.h"
#include "ui.h"            // ui_Switch2 / ui_TextArea1 / ui_TextArea2（SquareLine 生成，extern C）
#include "VoiceRecognizer.h"  // tts_speak：AI 回答语音播报
#include "lvgl.h"
#include <string.h>
#include <ctype.h>
#include <time.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mem_diag.h"       // 2026-10-15c：任务栈水位取证登记（纯诊断）
#include <esp_heap_caps.h>  // heap_caps_get_largest_free_block：建连失败时打印最大连续块
#include "wifi_ntp.h"      // g_weatherData / weatherMutex / get_epoch_time
#include "tempwet.h"       // dht_temp / dht_humi
#include "heart_spo2.h"    // heart_data / spo2_data
#include "power_mgr.h"     // 低功耗：AI 请求（TLS 重活）期间保持 CPU 全速
#include "qmc_compass.h"   // azimuth / dirBuf / qmc_available：把"当前朝向"喂给大模型
// weatherMutex 在 wifi_ntp.cpp 定义，main.cpp 已 extern；这里同样引用以加锁读天气
extern SemaphoreHandle_t weatherMutex;
// ==================== 配置 ====================
// ★ 在这里填入你的 DeepSeek API Key（官网 https://platform.deepseek.com 获取，形如 sk-xxxx）
//   留空/占位符时，模块会在 UI 上提示而不是崩溃。
#ifndef DEEPSEEK_API_KEY
#define DEEPSEEK_API_KEY  "REPLACE_WITH_API_KEY"
#endif
#define DEEPSEEK_URL      "https://api.deepseek.com/chat/completions"
#define DEEPSEEK_HOST     "api.deepseek.com"   // ★ 与 URL 同源：建连失败时用它单独判 DNS（见下方预检）
#define DEEPSEEK_MODEL    "deepseek-chat"
#define AI_Q_MAX          256    // 单条问题缓冲
#define AI_ANSWER_MAX     600    // 回答缓冲（屏幕小，实际显示会被系统提示限短）
#define AI_HISTORY_MAX    1500   // 对话历史累积缓冲（保留既往问答，仅开关关/退界面时清空）
// ★ 联网搜索兜底：让 AI 能回答外部实时/百科类问题，体验接近手机助手。
//   默认用「豆包搜索」（火山引擎，国内链路、每月 500 次免费，申请 https://console.volcengine.com/ark ）。
//   接口：POST https://open.feedcoopapi.com/search_api/web_search ，Bearer 鉴权。
//   未填 Key 时自动跳过搜索，仅用设备上下文回答（不影响已有功能）。
#define WEB_SEARCH_ENABLED      1
#ifndef WEB_SEARCH_API_KEY
#define WEB_SEARCH_API_KEY      "REPLACE_ME"   // ← 改成你的 Key
#endif
#define WEB_SEARCH_URL          "https://open.feedcoopapi.com/search_api/web_search"
#define WEB_SEARCH_AUTH_HDR     "Authorization"   // 豆包搜索用标准 Bearer
#define WEB_SEARCH_MAXRESULTS   3
#define WEB_SEARCH_CTX_MAX      1600
// ==================== 状态（跨任务）====================
static bool ai_chat_request(const char* question, char* out, size_t outLen);  // 前向声明
static String    https_read_body(HTTPClient& c);   // 前向声明（web_search 也用）
static String    extract_json(const String& raw);  // 前向声明：剥离 chunked 分帧字节
static char      g_answer[AI_ANSWER_MAX] = {0};
static volatile bool g_answer_ready = false;   // 后台任务(core0)置位，loop(core1)消费；volatile 防跨核缓存
static QueueHandle_t g_q = NULL;          // 小 FIFO 队列：真实问题按序处理，不被后续输入覆盖
static SemaphoreHandle_t g_ans_sem = NULL; // 回答消费同步：worker 等 UI 取走上一条回答后再处理下一条，避免 FIFO 下丢回答
static char      g_chat_history[AI_HISTORY_MAX] = {0};  // 累积的“你：Q / AI：A”对话历史
SemaphoreHandle_t g_netMutex = NULL;      // 全局网络锁（定义点）；串行化跨核 TLS，详见 ai_chat.h
static bool      g_searchUsable = true;   // 豆包搜索 Key 有效? 首次 invalid 后缓存为 false，省去后续多余 TLS
static unsigned long g_searchBackoffUntil = 0;  // 豆包网络级失败后的静默截止（避免每个问题都白等一次 connect 超时）
static bool      g_ai_on_screen = false;   // 当前是否停留在 screen7（退出后变 false，用于丢弃迟到的回答）
// 后台任务：联网问 DeepSeek（独立任务，避免阻塞 UI 主循环）
static void ai_worker_task(void* arg)
{
    (void)arg;
    char q[AI_Q_MAX];
    for (;;) {
        if (xQueueReceive(g_q, q, portMAX_DELAY) == pdTRUE) {
            // ★ 问答全程保持 CPU 全速：一次问答要建 2 次 TLS（豆包搜索 + DeepSeek），
            //   80MHz 下握手会明显变慢。本任务在 core0，与 core1 的 power_mgr 判定跨核，
            //   但 g_cpuHoldUntil 是 32 位原子写，安全。
            power_mgr_cpu_hold(60000);
            char ans[AI_ANSWER_MAX] = {0};
            ai_chat_request(q, ans, sizeof(ans));
            strlcpy(g_answer, ans, sizeof(g_answer));
            g_answer_ready = true;   // 仅置位，loop 中再写 LVGL（LVGL 非线程安全）
            // 等 UI 取走上一条回答后再处理下一条，避免 FIFO 队列下后到的回答把前一条覆盖丢失
            if (g_ans_sem) xSemaphoreTake(g_ans_sem, portMAX_DELAY);
        }
    }
}
// 罗盘方位字母 → 中文词。
// VoiceRecognizer.cpp 里已有一份 static dir_to_cn()，跨文件不可见，这里保一份等价实现
// （两处必须保持同一套译名，否则"语音问朝向"与"AI 答朝向"会说出不同的方位词）。
static const char* dir_letter_to_cn(const char* d)
{
    if (!d || !d[0]) return "未知";
    static const char* k[] = {"N","NNE","NE","ENE","E","ESE","SE","SSE",
                              "S","SSW","SW","WSW","W","WNW","NW","NNW"};
    static const char* v[] = {"正北","北东北","东北","东东北","正东","东东南","东南","南东南",
                              "正南","南西南","西南","西西南","正西","西西北","西北","北西北"};
    for (int i = 0; i < 16; i++)
        if (!strcmp(d, k[i])) return v[i];
    return "未知";
}
// 组装“设备实时数据”上下文，让通用大模型也能基于真实数据给出有用回答
static void build_device_context(char* buf, size_t len)
{
    int p = 0;
    // 当前时间
    time_t raw = get_epoch_time();
    struct tm* ti = localtime(&raw);
    const char* wk[] = {"日","一","二","三","四","五","六"};
    if (ti) {
        p += snprintf(buf+p, len-p, "当前时间:%04d-%02d-%02d %02d:%02d 星期%s\n",
                      ti->tm_year+1900, ti->tm_mon+1, ti->tm_mday,
                      ti->tm_hour, ti->tm_min, wk[ti->tm_wday]);
    } else {
        p += snprintf(buf+p, len-p, "当前时间:未知\n");
    }
    // 天气（加锁读，避免与后台 net_task 写竞争）
    if (weatherMutex && xSemaphoreTake(weatherMutex, pdMS_TO_TICKS(50)) == pdTRUE) {
        if (g_weatherData.city[0])
            p += snprintf(buf+p, len-p, "定位城市:%s\n", g_weatherData.city);
        p += snprintf(buf+p, len-p, "今日天气:%s %s~%s℃\n",
                      g_weatherData.todayText, g_weatherData.todayLow, g_weatherData.todayHigh);
        p += snprintf(buf+p, len-p, "明日天气:%s %s~%s℃\n",
                      g_weatherData.tomorrowText, g_weatherData.tomorrowLow, g_weatherData.tomorrowHigh);
        p += snprintf(buf+p, len-p, "后天天气:%s %s~%s℃\n",
                      g_weatherData.afterText, g_weatherData.afterLow, g_weatherData.afterHigh);
        xSemaphoreGive(weatherMutex);
    } else {
        p += snprintf(buf+p, len-p, "天气:暂未获取\n");
    }
    // 温湿度 / 心率血氧
    p += snprintf(buf+p, len-p, "室内温湿度:%.1f℃, %.0f%%\n", dht_temp, dht_humi);
    if (heart_data>0 && spo2_data>0)
        p += snprintf(buf+p, len-p, "最近心率/血氧:%d次/分, %d%%\n", heart_data, spo2_data);
    else
        p += snprintf(buf+p, len-p, "心率/血氧:未测量\n");
    // ★★ 2026-10-20：补上电子罗盘朝向 ★★
    //   此前 [设备实时数据] 里【完全没有方位信息】，于是 AI 聊天模式打开后问
    //   “我现在朝向哪里”，DeepSeek 只能回“我无法获取你的方位”之类 ⇒ 用户侧等于没反应。
    //   注意：azimuth / dirBuf 由 core1 的罗盘循环每 800ms 刷新一次，这里只【读缓存】，
    //   绝不在 core0 调 qmc_read()（I2C 非线程安全，且与 MAX3010x 共用 qmcWire 总线）。
    if (qmc_available())
        p += snprintf(buf+p, len-p, "当前朝向:%s,方位角%d度(0度=正北,90度=正东)\n",
                      dir_letter_to_cn(dirBuf), azimuth);
    else
        p += snprintf(buf+p, len-p, "当前朝向:罗盘未检测到\n");
    p += snprintf(buf+p, len-p,
                  "设备可执行的指令:打开/关闭灯; 查天气/温湿度/时间/心率血氧/朝向方位。\n");
    if (p >= (int)len) buf[len-1]=0;
}
// ---------- 联网搜索兜底 ----------
// ★ 2026-10-14 改为「白名单」★
// 原实现是黑名单（除设备数据/闲聊外一律搜索）→ 绝大多数常识/学科问题都白建一次 TLS，
// 每次多花 3~5 秒；豆包不可达时更糟（connect 8s + read 15s = 最坏 23 秒）。
// 这是"说完要等很久才回答"的主因。改为：命中"实时/外部信息"信号才搜，
// 其余直接交给 DeepSeek（它自身知识足够回答常识问题），等待显著缩短。
static bool should_web_search(const char* q)
{
    if (!q || !*q) return false;
    // 闸门一：设备自身已有数据/能力的领域 → 一律不搜（用 [设备实时数据] 回答，省一次 TLS）
    // ★ 2026-10-20：补 朝向/方位/指南针/罗盘。此前只有 "方向"，而实际问法是
    //   “我现在朝向哪里”——不含“方向”子串，却含“现在” ⇒ 反而命中闸门二去白搜一次豆包。
    if (strstr(q,"天气")||strstr(q,"温度")||strstr(q,"湿度")||strstr(q,"心率")||strstr(q,"血氧")||
        strstr(q,"灯")||strstr(q,"亮度")||strstr(q,"时间")||strstr(q,"几点")||strstr(q,"首页")||
        strstr(q,"主页")||strstr(q,"温湿度")||strstr(q,"温室")||strstr(q,"方向")||
        strstr(q,"朝向")||strstr(q,"方位")||strstr(q,"指南针")||strstr(q,"罗盘"))
        return false;
    // 闸门二：仅命中"实时/外部信息"信号才搜索（其余交给 DeepSeek 自身知识，避免白等一次 TLS）
    static const char* kw[] = {
        "新闻","最新","实时","刚刚","今天","昨天","明天","后天","现在","目前","近期","最近",
        "股票","股价","大盘","指数","汇率","油价","金价","房价","票价","比分","赛程","赛果",
        "排名","排行","榜单","价格","多少钱","报价","上市","新政","政策","通知","公告",
        "限行","航班","火车","高铁","路况","堵车","疫情","空气质量"
    };
    for (size_t i = 0; i < sizeof(kw)/sizeof(kw[0]); i++)
        if (strstr(q, kw[i])) return true;
    return false;
}
// 纯闲聊/常识类问题（笑话、聊天、问候等）不需要联网搜索，也别浪费一次 TLS 连接
static bool is_pure_chat(const char* q)
{
    if (!q || !*q) return false;
    return strstr(q,"笑话")||strstr(q,"joke")||strstr(q,"聊天")||strstr(q,"闲聊")||
           strstr(q,"你好")||strstr(q,"您好")||strstr(q,"谢谢")||strstr(q,"感谢")||
           strstr(q,"故事")||strstr(q,"诗歌")||strstr(q,"首诗")||strstr(q,"绕口令")||
           strstr(q,"你是谁")||strstr(q,"你叫什么")||strstr(q,"会什么")||strstr(q,"能做什么");
}
// 调用「豆包搜索」API，把前 N 条结果正文/摘要拼到 out（用 " | " 分隔，便于模型阅读）。
// 返回是否拿到结果；未配置 Key / 未联网 / 解析失败 均返回 false 且不阻塞主流程。
// 接口：POST https://open.feedcoopapi.com/search_api/web_search （火山引擎，Bearer 鉴权）
static bool web_search(const char* q, char* out, size_t outLen)
{
    out[0] = 0;
#if WEB_SEARCH_ENABLED
    if (!g_searchUsable) return false;   // 首次已确认 Key 无效，直接跳过，省一次 TLS
    // ★ 网络级失败退避：豆包不可达时，不要让"每个问题"都白等一次 connect 超时（曾是最坏 23s 的尾巴）
    if (millis() < g_searchBackoffUntil) return false;
    if (!WEB_SEARCH_API_KEY[0] || strncmp(WEB_SEARCH_API_KEY, "在此填入", 4) == 0) {
        g_searchUsable = false;
        return false;
    }
    if (WiFi.status() != WL_CONNECTED) return false;
    const unsigned long tS0 = millis();
    Serial.printf("[SEARCH] 开始: %.40s\n", q);
    WiFiClientSecure client; client.setInsecure();
    HTTPClient http;
    // ★ 时间预算收紧：原 connect 8s + read 15s（最坏 23s，且整段钉在"说完→回答"的关键路径上）。
    //   联网搜索只是"锦上添花"：超时就放弃、直接问 DeepSeek，绝不让用户为它干等。
    http.setConnectTimeout(3000); http.setTimeout(4500);
    if (!http.begin(client, String(WEB_SEARCH_URL))) {
        g_searchBackoffUntil = millis() + 300000UL;
        Serial.printf("[SEARCH] 失败(begin) 耗时=%lums → 退避 5 分钟\n", millis() - tS0);
        return false;
    }
    http.addHeader("Content-Type", "application/json");
    http.addHeader(WEB_SEARCH_AUTH_HDR, String("Bearer ") + WEB_SEARCH_API_KEY);
    // 豆包搜索：POST JSON。Query 限 100 字符，SearchType=web，Count 控制条数
    JsonDocument req;
    String query = q;
    if (query.length() > 100) query = query.substring(0, 100);
    req["Query"] = query;
    req["SearchType"] = "web";
    req["Count"] = WEB_SEARCH_MAXRESULTS;
    JsonObject filter = req["Filter"].to<JsonObject>();
    filter["NeedContent"] = true;          // 尽量返回含正文的结果，便于模型引用
    String body; serializeJson(req, body);
    int code = http.POST(body);
    if (code != HTTP_CODE_OK) {
        String resp = http.getString();
        http.end();
        // code<=0 属连接层失败（DNS/连不上/超时）→ 退避 5 分钟；4xx/5xx 只算本次失败，不退避
        if (code <= 0) g_searchBackoffUntil = millis() + 300000UL;
        Serial.printf("[SEARCH] 失败(http=%d) 耗时=%lums%s\n",
                      code, millis() - tS0, (code <= 0) ? " → 退避 5 分钟" : "");
        return false;
    }
    String resp = https_read_body(http); http.end();
    resp = extract_json(resp);   // 同 DeepSeek：过滤 chunked 分帧字节
    JsonDocument doc;
    if (deserializeJson(doc, resp)) {
        Serial.printf("[SEARCH] 解析失败 耗时=%lums\n", millis() - tS0);
        return false;
    }
    const char* ec = doc["ResponseMetadata"]["Error"]["Code"] | "";
    if (strstr(ec, "invalid_api_key")) {
        g_searchUsable = false;   // 缓存：后续问题不再发起搜索，避免白建 TLS 挤占堆内存
    }
    JsonArray results = doc["Result"]["WebResults"].as<JsonArray>();
    if (results.isNull()) {
        Serial.printf("[SEARCH] 无结果 耗时=%lums\n", millis() - tS0);
        return false;
    }
    int n = 0;
    const char* sep = "";
    for (JsonObject r : results) {
        // 优先取正文(Content)，缺失时回退短片段(Snippet)；单条约限 420 字避免撑爆上下文
        const char* raw = r["Content"] | r["Snippet"] | r["Abstract"] | "";
        if (raw && *raw) {
            char item[420];
            strncpy(item, raw, sizeof(item)-1);
            item[sizeof(item)-1] = 0;
            size_t need = strlen(item) + 3;
            if (strlen(out) + need < outLen - 4) {
                strcat(out, sep); strcat(out, item); sep = " | ";
                if (++n >= WEB_SEARCH_MAXRESULTS) break;
            }
        }
    }
    Serial.printf("[SEARCH] 完成 耗时=%lums 条数=%d 共%u字节\n",
                  millis() - tS0, n, (unsigned)strlen(out));
#endif
    return *out != 0;
}
// 稳健读取 HTTPS 响应体：兼容 Content-Length 与 chunked，规避 ESP32 HTTPClient
// 在部分服务器上 getString() 偶发返回空的问题（调用方需在 https.end() 之前调用）。
static String https_read_body(HTTPClient& c)
{
    String body;
    int len = c.getSize();
    WiFiClient* st = c.getStreamPtr();
    if (!st) return body;
    if (len > 0) {
        char buf[512];
        int got = 0;
        while (got < len) {
            int want = len - got; if (want > (int)sizeof(buf)) want = sizeof(buf);
            int r = st->readBytes(buf, want);
            if (r <= 0) break;
            body.concat(buf, r); got += r;
        }
    } else {
        // chunked 或未知长度：读到连接断开或超时(4s)
        unsigned long t = millis();
        while (c.connected() || st->available()) {
            if (st->available()) {
                char buf[256];
                int r = st->readBytes(buf, sizeof(buf));
                if (r > 0) { body.concat(buf, r); t = millis(); }
                else break;
            } else if (millis() - t > 4000) {
                break;
            } else {
                delay(2);
            }
        }
    }
    return body;
}
// 从可能带 chunked 分帧字节（如 "23e\r\n{...}\r\n0\r\n"）的响应体中，提取最外层 JSON 对象。
// 对话补全/搜索接口的响应都是一个完整 JSON 对象，取「第一个 '{' 到最后一个 '}'」即可剥离分帧垃圾。
static String extract_json(const String& raw)
{
    int s = raw.indexOf('{');
    int e = raw.lastIndexOf('}');
    if (s < 0 || e <= s) return raw;          // 找不到就原样返回，交给后续解析处理
    return raw.substring(s, e + 1);
}
// 真正的 HTTPS 请求（运行在后台任务，可阻塞）
static bool ai_chat_request(const char* question, char* out, size_t outLen)
{
    if (!question || !*question) { snprintf(out, outLen, "（问题为空）"); return false; }
    if (strncmp(DEEPSEEK_API_KEY, "在此填入", 4) == 0) {
        snprintf(out, outLen, "请先在 ai_chat.cpp 填入 DeepSeek API Key");
        return false;
    }
    if (WiFi.status() != WL_CONNECTED) {
        snprintf(out, outLen, "未连接 WiFi，无法访问 AI");
        return false;
    }
    // 采集设备实时数据，注入 system 提示，使通用模型也能给出真实有用的回答
    char ctx[512];
    build_device_context(ctx, sizeof(ctx));
    // ---- 以下为网络操作：全程持 g_netMutex，杜绝与百度 ASR(core1) 跨核并发 TLS 挤爆共享堆 ----
    // 分段计时：锁等待 / 联网搜索 / 回答生成 —— 用于定位"说完要等很久"到底卡在哪一段
    const unsigned long tLock0 = millis();
    if (g_netMutex == NULL || xSemaphoreTake(g_netMutex, pdMS_TO_TICKS(25000)) != pdPASS) {
        snprintf(out, outLen, "网络忙，请稍后再试");
        return false;
    }
    const unsigned long tLocked = millis();
    if (tLocked - tLock0 > 300) {   // 只在与其它 TLS 争锁时提示，正常为 0
        Serial.printf("[AI] 等待网络锁 %lums（与地图/天气/遥测争用）\n", tLocked - tLock0);
    }
    // 堆内存守卫：剩余堆过低时跳过非必需的搜索；若仍过低则放弃本次请求，保护系统不崩
    bool lowHeap = (ESP.getFreeHeap() < 20000);
    char webBuf[WEB_SEARCH_CTX_MAX] = {0};
    if (!lowHeap && should_web_search(question) && !is_pure_chat(question)) {
        web_search(question, webBuf, sizeof(webBuf));   // 无效 Key 已缓存时会自动跳过
    } else if (!lowHeap) {
        Serial.println("[SEARCH] 跳过（非实时类问题，直接问 DeepSeek）");
    }
    const unsigned long tSearch = millis();
    char sysBuf[2600];
    snprintf(sysBuf, sizeof(sysBuf),
        "你是一台嵌入式设备上的语音助手，性格亲切、乐于闲聊，可以正常讲笑话、聊天、回答常识问题。"
        "当用户的问题涉及天气、时间、温湿度、心率血氧、朝向方位或设备控制时，优先使用下面[设备实时数据]里的真实数据来回答"
        "（不要说自己无法获取这些信息）。用中文、简洁，不超过50个字。\n[设备实时数据]\n%s", ctx);
    if (webBuf[0]) {
        strncat(sysBuf, "\n[联网搜索结果]（参考以下实时/外部信息回答，并在回答中注明信息来源）:\n",
                sizeof(sysBuf) - strlen(sysBuf) - 1);
        strncat(sysBuf, webBuf, sizeof(sysBuf) - strlen(sysBuf) - 1);
    }
    // DeepSeek 主 TLS 也加内存门槛：堆过低时放弃本次 AI 对话（而非硬闯 TLS 触发 SHA/bignum OOM → PANIC）。
    // 与 web_search 分支一致的 lowHeap 判据（<20KB）；AI 聊天偶发失败可重试，设备重启代价更大。
    if (ESP.getFreeHeap() < 20000) {
        snprintf(out, outLen, "设备内存紧张，稍后再试");
        xSemaphoreGive(g_netMutex);
        Serial.printf("[AI] 放弃 DeepSeek：heap 过低(%u < 20KB)\n", (unsigned)ESP.getFreeHeap());
        return false;
    }
    const unsigned long tDs0 = millis();
    WiFiClientSecure client;
    client.setInsecure();           // 跳过证书校验（原型用；生产建议内置 CA）
    HTTPClient https;
    https.setConnectTimeout(5000);  // 原 8000：连接握手 5s 足够，避免 DNS/建连异常时白等
    https.setTimeout(20000);        // 读超时保持 20s：生成 200 token 需要时间，不能压缩
    if (!https.begin(client, String(DEEPSEEK_URL))) {
        snprintf(out, outLen, "无法连接 DeepSeek");
        xSemaphoreGive(g_netMutex);
        return false;
    }
    https.addHeader("Content-Type", "application/json");
    https.addHeader("Authorization", String("Bearer ") + DEEPSEEK_API_KEY);
    // 组装请求体：system 注入设备数据+助手人设
    JsonDocument doc;
    doc["model"] = DEEPSEEK_MODEL;
    doc["stream"] = false;
    doc["max_tokens"] = 200;
    JsonArray msgs = doc["messages"].to<JsonArray>();
    JsonObject sys = msgs.add<JsonObject>();
    sys["role"] = "system";
    sys["content"] = sysBuf;
    JsonObject usr = msgs.add<JsonObject>();
    usr["role"] = "user";
    usr["content"] = question;
    String body;
    serializeJson(doc, body);
    String resp;   // ★ 提前声明：建连失败后重试成功时，要在同一处接住响应体

    // ★ DNS 预检（纯取证，不改行为）：天气/ASR/DeepSeek 用的都是域名，
    //   而设备能走通的救援后端是裸 IP（不需要 DNS）。若 hostByName 失败，
    //   WiFiClientSecure::connect 会直接返回 0 且**不写 _lastError**，
    //   最终在 HTTPClient 里同样表现为 code=-1 —— 先分开测，日志才判得出来到底是 DNS 还是 TLS。
    IPAddress dsIp;
    if (!WiFi.hostByName(DEEPSEEK_HOST, dsIp)) {
        Serial.printf("[AI] DeepSeek DNS 解析失败 host=%s heap=%u\n",
                      DEEPSEEK_HOST, (unsigned)ESP.getFreeHeap());
    } else {
        Serial.printf("[AI] DeepSeek DNS OK -> %s\n", dsIp.toString().c_str());
    }

    int code = https.POST(body);
    if (code < 0) {
        // ★ code<0 是 HTTPClient 的「连接阶段」负错误码（-1 = HTTPC_ERROR_CONNECTION_REFUSED），
        //   含义是 DNS / TCP / TLS 握手任一环没走通，**不是** DeepSeek 返回的 HTTP 状态码
        //   （Key 失效会是 401、余额不足会是 402、限流会是 429）。
        //   本机实测同一病根已在天气链路复现：mbedTLS 报 -32512 = MBEDTLS_ERR_SSL_ALLOC_FAILED
        //   + `esp-sha: Failed to allocate buf memory` —— 都是握手期内部分配不足。
        char errBuf[96] = {0};
        int sslErr = client.lastError(errBuf, sizeof(errBuf));   // 0 = 卡在 DNS/建连之前；否则为 mbedTLS 错误码
        Serial.printf("[AI] DeepSeek 建连失败 code=%d sslErr=%d(%s) heap=%u maxblk=%u rssi=%d\n",
                      code, sslErr, errBuf[0] ? errBuf : "-",
                      (unsigned)ESP.getFreeHeap(),
                      (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
                      (int)WiFi.RSSI());
        client.stop();   // 立刻关掉半开的 socket/mbedTLS 上下文，把内部 DRAM 还给重试
        // 这类失败多为瞬时（握手期分配撞车），隔一小会儿重试一次通常即可成功。
        // AI 聊天偶发失败可重试，让用户重新说一遍的代价更大。
        vTaskDelay(pdMS_TO_TICKS(600));
        if (ESP.getFreeHeap() >= 20000) {
            WiFiClientSecure c3; c3.setInsecure(); c3.setHandshakeTimeout(5000);
            HTTPClient h3; h3.setConnectTimeout(8000); h3.setTimeout(20000);
            if (h3.begin(c3, String(DEEPSEEK_URL))) {
                h3.addHeader("Content-Type", "application/json");
                h3.addHeader("Authorization", String("Bearer ") + DEEPSEEK_API_KEY);
                code = h3.POST(body);
                if (code == HTTP_CODE_OK) resp = https_read_body(h3);
                else if (code < 0) {
                    char e2[96] = {0};
                    int s2 = c3.lastError(e2, sizeof(e2));
                    Serial.printf("[AI] DeepSeek 重试仍失败 code=%d sslErr=%d(%s) heap=%u maxblk=%u\n",
                                  code, s2, e2[0] ? e2 : "-",
                                  (unsigned)ESP.getFreeHeap(),
                                  (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
                }
                h3.end();
            }
            Serial.printf("[AI] DeepSeek 建连重试 -> code=%d heap=%u\n",
                          code, (unsigned)ESP.getFreeHeap());
        }
    }
    if (code != HTTP_CODE_OK) {
        if (code > 0) {   // 只有真实 HTTP 状态码才有响应体可读（code<0 时连接已断）
            String errBody = https.getString();
            Serial.printf("[AI] DeepSeek HTTP %d body=%.200s\n", code, errBody.c_str());
        }
        snprintf(out, outLen, "DeepSeek 返回错误(%d)", code);
        https.end();
        xSemaphoreGive(g_netMutex);
        return false;
    }
    if (resp.length() == 0) resp = https_read_body(https);
    https.end();
    resp = extract_json(resp);   // 剥离 chunked 分帧字节（23e\r\n … \r\n0\r\n），确保 JSON 可解析
    if (resp.length() == 0) {
        // 偶发空响应（ESP32 HTTPS 在部分服务器上 getString 会返回空），重试一次
        // 持锁期间重试，不会与 ASR 并发，避免再次触发堆分配竞争
        WiFiClientSecure c2; c2.setInsecure();
        HTTPClient h2; h2.setConnectTimeout(5000); h2.setTimeout(20000);
        if (h2.begin(c2, String(DEEPSEEK_URL))) {
            h2.addHeader("Content-Type", "application/json");
            h2.addHeader("Authorization", String("Bearer ") + DEEPSEEK_API_KEY);
            if (h2.POST(body) == HTTP_CODE_OK) {
                resp = https_read_body(h2);
            }
            h2.end();
        }
    }
    JsonDocument rdoc;
    DeserializationError err = deserializeJson(rdoc, resp);
    if (err) { snprintf(out, outLen, "回答解析失败"); xSemaphoreGive(g_netMutex); return false; }
    if (rdoc["choices"].isNull() || rdoc["choices"].size() == 0) {
        snprintf(out, outLen, "（无回答内容）"); xSemaphoreGive(g_netMutex); return false;
    }
    const char* ans = rdoc["choices"][0]["message"]["content"];
    if (!ans || !*ans) { snprintf(out, outLen, "（无有效回答）"); xSemaphoreGive(g_netMutex); return false; }
    strlcpy(out, ans, outLen);
    // 分段耗时汇总：锁等待 / 联网搜索 / 回答生成 —— 下次抓串口即可一眼定位瓶颈
    Serial.printf("[AI] 耗时 锁等待=%lums 搜索=%lums 回答=%lums 合计=%lums\n",
                  tLocked - tLock0, tSearch - tLocked, millis() - tDs0, millis() - tLock0);
    xSemaphoreGive(g_netMutex);
    return true;
}
// ==================== 对外 API ====================
void ai_chat_init(void)
{
    if (g_netMutex == NULL) g_netMutex = xSemaphoreCreateMutex();  // 全局网络锁：串行化跨核 TLS
    if (g_ans_sem == NULL) { g_ans_sem = xSemaphoreCreateBinary(); xSemaphoreGive(g_ans_sem); }
    g_q = xQueueCreate(3, AI_Q_MAX);   // 小 FIFO：真实问题按序处理，不被后续输入覆盖
    if (!g_q) {  return; }
    // 后台任务跑在 core 0（与 net_task 同核，但远离 UI 主循环 core 1），
    // 这样“思考中”等待期间 UI 仍流畅刷新。栈加大以容纳搜索/请求缓冲。
    // 栈按 [MEMTASK] 实测砍：声明 16384 时 remain=9180（峰值 7204），砍到 12288 仍留 ~5KB 余量。
    // ⚠️ 这个任务要串行跑三段 TLS（百度 ASR → 豆包 → DeepSeek），别再往下砍。
    static TaskHandle_t hAiWorker = NULL;
    xTaskCreatePinnedToCore(ai_worker_task, "ai_worker", 12288, NULL, 2, &hAiWorker, 0);
    memDiagRegister("ai_worker", hAiWorker, 12288);   // 常驻任务，登记后主循环会打它的栈水位
}
bool ai_chat_is_enabled(void)
{
    if (!ui_Switch2) return false;            // screen7 尚未创建则视为关闭
    return lv_obj_has_state(ui_Switch2, LV_STATE_CHECKED);
}
static void ai_chat_clear_chat(void);   // 前向声明（定义见下方，供 ai_chat_set_enabled 调用）
void ai_chat_set_enabled(bool on)
{
    if (!ui_Switch2) return;
    if (on) {
        lv_obj_add_state(ui_Switch2, LV_STATE_CHECKED);
        g_ai_on_screen = true;                // 切到 screen7 后其 LOADED 事件也会置位，这里先置位保证即时生效
    } else {
        lv_obj_clear_state(ui_Switch2, LV_STATE_CHECKED);
        ai_chat_clear_chat();                 // 关闭并清空聊天记录（g_ai_on_screen=false）
    }
}
void ai_chat_handle_question(const char* question)
{
    if (!question || !*question) return;
    // 累积问题到对话历史（保留既往问答，仅开关关/退界面时清空）
    size_t hl = strlen(g_chat_history);
    if (hl + strlen(question) + 12 < AI_HISTORY_MAX) {
        strcat(g_chat_history, "你：");
        strcat(g_chat_history, question);
        strcat(g_chat_history, "\n");
    }
    if (ui_TextArea1) lv_textarea_set_text(ui_TextArea1, question);   // 回显最新提问
    // 显示含本次提问的历史，并附“思考中”占位（占位不写入历史，回答到达后自然消失）
    char disp[AI_HISTORY_MAX + 32];
    snprintf(disp, sizeof(disp), "%s（AI 思考中…）\n", g_chat_history);
    if (ui_TextArea2) lv_textarea_set_text(ui_TextArea2, disp);
    // 投递后台任务：FIFO（xQueueSend 不覆盖），保证真实问题按序处理、不被后续输入挤掉
    if (g_q) {
        char qbuf[AI_Q_MAX];
        strlcpy(qbuf, question, sizeof(qbuf));
        xQueueSend(g_q, qbuf, 0);   // 满则丢弃（极少发生），不覆盖旧问题
    }
}
// 清空聊天记录：问题区/回答区文本、后台尚未刷新的回答，并标记已离开聊天界面。
// 无论“开关关闭”还是“退出 screen7”都调用它，保证清掉后不再因迟到回答而复现。
static void ai_chat_clear_chat(void)
{
    if (ui_TextArea1) lv_textarea_set_text(ui_TextArea1, "");
    if (ui_TextArea2) lv_textarea_set_text(ui_TextArea2, "");
    g_answer[0] = 0;
    g_answer_ready = false;
    g_chat_history[0] = 0;   // 清空累积的对话历史
    g_ai_on_screen = false;
}
// 把 AI 回答规整成可播报文本：换行转空格、按整 UTF-8 字符截断（百度 TTS 单次有长度上限，
// 直接按字节截会切出半个汉字变乱码）。抽成独立函数，供"在聊天界面"与"不在聊天界面"两条路径共用。
static void speak_answer(const char* a)
{
    if (!a || !*a) return;
    char speech[600];
    size_t j = 0;
    for (const char* p = a; *p && j + 1 < sizeof(speech) - 12; ) {
        if (*p == '\n' || *p == '\r') { speech[j++] = ' '; p++; continue; }
        int cl = 1; unsigned char c = (unsigned char)*p;
        if      ((c & 0xF0) == 0xF0) cl = 4;
        else if ((c & 0xE0) == 0xE0) cl = 3;
        else if ((c & 0xC0) == 0xC0) cl = 2;
        if (j + cl >= sizeof(speech) - 12) break;   // 留余量给结尾
        for (int k = 0; k < cl; k++) speech[j++] = p[k];
        p += cl;
    }
    speech[j] = 0;
    if (j) tts_speak(speech);
}
void ai_chat_poll(void)
{
    if (!g_answer_ready) return;
    // 开关已关：用户已明确关掉智能聊天 → 丢弃迟到回答。
    // （这条必须保留，否则关掉开关后设备还会突然说一句，像"自己在说话"。）
    if (!ai_chat_is_enabled()) {
        g_answer_ready = false;
        g_answer[0] = 0;
        if (g_ans_sem) xSemaphoreGive(g_ans_sem);   // 释放，避免 worker 永久阻塞
        return;
    }
    g_answer_ready = false;
    const char* a = g_answer[0] ? g_answer : "（无回答）";
    // ★★ 2026-10-20 关键修复：用嘴提问时，人通常【不在 screen7】★★
    //   旧判断是 `if (!g_ai_on_screen || !ai_chat_is_enabled())` 一律丢弃 ⇒
    //   喊“炬航助手 我现在朝向哪里”时，AI 其实已经答出来了，却被这里静默扔掉：
    //   不播报、不写界面、不切屏 ⇒ 用户侧看到的就是"完全没有反应"。
    //   现在：不在聊天界面时【只播报、不写界面】（界面文本已清空，不能再复现），
    //   保证"用嘴问的，用嘴答"。
    if (!g_ai_on_screen) {
        speak_answer(a);
        if (g_ans_sem) xSemaphoreGive(g_ans_sem);   // 通知 worker 可处理下一条
        return;
    }
    // 把回答追加进对话历史（保留既往问答）
    size_t hl = strlen(g_chat_history);
    if (hl + strlen(a) + 12 < AI_HISTORY_MAX) {
        strcat(g_chat_history, "AI：");
        strcat(g_chat_history, a);
        strcat(g_chat_history, "\n\n");
    }
    if (ui_TextArea2) lv_textarea_set_text(ui_TextArea2, g_chat_history);
    speak_answer(a);   // 语音播报 AI 回答（与"不在聊天界面"分支共用同一套截断逻辑）
    if (g_ans_sem) xSemaphoreGive(g_ans_sem);   // 通知 worker 可处理下一条
}
// switch2 关闭时清空聊天记录（抗重导：写在 src，重导不会丢）
static void on_switch2_changed(lv_event_t* e)
{
    if (lv_event_get_code(e) != LV_EVENT_VALUE_CHANGED) return;
    if (!lv_obj_has_state(ui_Switch2, LV_STATE_CHECKED)) {
        ai_chat_clear_chat();
    }
}
// 进入 screen7：标记“在聊天界面”，并丢弃进入前可能残留的迟到回答
static void on_screen7_loaded(lv_event_t* e)
{
    (void)e;
    g_ai_on_screen = true;
    g_answer_ready = false;
}
// 离开 screen7：清空聊天记录（保留开关当前状态，由下次进入重新累积）
static void on_screen7_unloaded(lv_event_t* e)
{
    (void)e;
    ai_chat_clear_chat();
}
void ai_chat_screen7_init(void)
{
    if (ui_Switch2) {
        lv_obj_add_event_cb(ui_Switch2, on_switch2_changed, LV_EVENT_VALUE_CHANGED, NULL);
    }
    if (ui_Screen7) {
        lv_obj_add_event_cb(ui_Screen7, on_screen7_loaded,   LV_EVENT_SCREEN_LOADED,   NULL);
        lv_obj_add_event_cb(ui_Screen7, on_screen7_unloaded, LV_EVENT_SCREEN_UNLOADED, NULL);
    }
}
