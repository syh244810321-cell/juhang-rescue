#ifndef AI_CHAT_H
#define AI_CHAT_H

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// ===== DeepSeek 智能聊天模块 =====
// 屏幕 screen7 的 switch2 打开即进入“AI 聊天”模式：
//   语音识别到的内容（去掉唤醒词）会作为问题写入 textarea1，
//   然后由后台任务请求 DeepSeek，回答写入 textarea2。

// 模块初始化（创建后台请求任务与队列），需在 ui_init() 之后调用。
void ai_chat_init(void);

// 把 screen7 的 switch2 “关闭即清空聊天”逻辑挂上（抗 SquareLine 重导，写在 src）。
void ai_chat_screen7_init(void);

// 每轮 loop 调用：把后台返回的回答刷到 textarea2（必须在 LVGL 主循环上下文调用）。
void ai_chat_poll(void);

// 读取 screen7 的 switch2 状态：true=AI 聊天已开启。
bool ai_chat_is_enabled(void);

// 由语音指令调用：打开/关闭 AI 聊天（等价手动拨动 screen7 的 switch2）。
//   on=true  → 置 switch2 为选中并标记在聊天界面（如当前不在 screen7 会切到 screen7）；
//   on=false → 取消选中并清空聊天记录。
void ai_chat_set_enabled(bool on);

// 由语音识别在 AI 模式下调用：展示问题并触发一次 DeepSeek 请求。
void ai_chat_handle_question(const char* question);

#ifdef __cplusplus
}
#endif

#endif // AI_CHAT_H
