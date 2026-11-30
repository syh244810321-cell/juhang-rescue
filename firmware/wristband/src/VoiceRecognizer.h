#ifndef VOICE_RECOGNIZER_H
#define VOICE_RECOGNIZER_H

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// ===== I2S1 引脚 (INMP441) =====
// INMP441 的 L/R 引脚必须接地(GND) → 输出在【左声道】，故下方 I2S 用 ONLY_LEFT
#define VREC_BCLK  5
#define VREC_WS    6
#define VREC_SD    14

// ===== 录音 =====
#define VREC_RATE       8000
#define VREC_DURATION   4000    // 4 秒（本板有 OPI PSRAM，录音缓冲已放 PSRAM；64KB 缓冲≈4s@8k）
#define VREC_DURATION_MIN   700 // 最短录音(句首保护)：避免一启动就因瞬间静音过早结束
#define ENDPOINT_SILENCE_MS 1200 // ★700→1200：实测句中停顿 >0.7s 会把长句截成两半
#define VREC_BUF_SIZE   (VREC_RATE * 2 * VREC_DURATION / 1000)  // 64000 字节

// ===== 预滚缓冲（pre-roll）★ 2026-10-14 新增 =====
// 实测根因：VAD 必须连续 VAD_FRAMES 帧超阈值才进录音态，这 ~190ms 的音频只被拿去算 RMS、
// 从未写入 g_buf ⇒ 句首第一个字被吃掉（"炬航助手"→"航助手"、"我不在温州"→"温州"）。
// 预滚缓冲常驻保留最近 PREROLL_MS 的音频；VAD 触发时先把它垫进 g_buf，即可补回句首。
#define PREROLL_MS      500
#define PREROLL_SAMPLES (VREC_RATE * PREROLL_MS / 1000)   // 4000 样本 @8k = 8KB

// ===== 音频前端 =====
// INMP441 为 24bit，数据左对齐在 I2S 32bit 槽的 [31:8]。
// 24→16 右移位数：理论无增益值=16；数值越小音量越大。
// ★★ 2026-10-14 二次修正（"说什么都没反应"的真凶）★★
//   INMP441 24bit 数据 D 左对齐在 32bit 槽 [31:8]，即 raw = D<<8，|D|max = 8,388,607。
//   ⇒ raw>>16 = D>>8，结果 |值|max = 32767，【正好卡在 int16 边界，数学上永不溢出】= 无损映射点。
//   ⇒ raw>>15 = D>>7，max 65535 > 32767 ⇒ 强转 int16 会【溢出回绕】，产生 ±32000 假峰
//      （历史上看到的"峰值 31686/32736"就是回绕假象，不是真实信号）。
//   ⇒ raw>>17 = D>>9，比无损点又砍一半(−6dB)，白丢 6dB 信噪比。
//   实测（wb_voice10.txt，200s）：MIC_SHIFT=17 下用户说话 peak 仅 1013、rms 仅 113，
//   且 95 次待机采样里 rms 最大只有 36 —— 绝大多数说话【连 VAD 阈值 60 都到不了】⇒ 完全没反应。
//   ⇒ 定为 16：拿回 6dB、彻底消除回绕风险。此后严禁再调此值（要改电平请改 AGC）。
#define MIC_SHIFT        16
// 去直流偏置 + 自动增益(AGC)：把有效语音峰值拉到 ~20000，保证百度收到稳定电平
// ★ 2026-10-14：8.0→16.0。MIC_SHIFT=16 下"远讲/小声"的 peak 仍可能只有 600~2000，
//   ×8 最多到 16000、往往不够，×16 可让这类语音达到 9600~20000（本机实测待机说话 peak 也就
//   2 千出头）。底噪不会被拉爆：AGC 只作用于已通过 MIN_SPEECH_PEAK 的录音，且循环内有 clip 保护。
#define AGC_TARGET_PEAK  20000  // AGC 目标峰值
#define AGC_MAX_GAIN     16.0f  // AGC 最大放大倍数(防止把底噪也拉满量程)

// ===== VAD =====
// ★ 2026-10-14 二次标定（随 MIC_SHIFT 17→16、HP_COEF fc 400→150Hz 同步等比放大）：
//   MIC_SHIFT 17→16 ⇒ 电平 ×2；HP_COEF 0.528→0.79 ⇒ 语音低频回来，rms 再涨约 ×2。合计约 ×4：
//   底噪 rms 4~36 → 约 16~144；说话起音 rms 113 → 约 450。
//   ⇒ 取 120：夹在"底噪上限 ~144"与"说话 ~450"之间、偏保守端（宁可稍不灵敏，也不要误触发录音洪流）。
//   ⚠️ 待新版日志里的 `底噪EMA=`/`说话rms` 实测值做精确校准。
#define VAD_THRESHOLD   120     // 录音前VAD触发阈值；调低更灵敏，调高抗噪声误触发
#define VAD_FRAMES      3       // 连续触发帧数(减少单帧噪声误触发)
#define VAD_CHUNK       512     // 每帧采样数
// ★★ 2026-10-14 二次修正（"说完完全没反应"的真凶）★★
//   本门限必须与 MIC_SHIFT / HP_COEF 同步标定，凡是改增益就必须等比重算本值（历史上连续踩坑）：
//     旧：MIC_SHIFT=15 时定 3000。
//     一轮前：误改成 1500（降幅只 ÷2，而同期的 VAD_THRESHOLD 降了 ÷8.3）⇒ 两门限严重脱节，
//     5 次"开始录音"、0 次"录音结束"、0 条日志，全被静默丢弃（已加日志，见 .cpp）。
//   本轮：MIC_SHIFT 17→16 且 HP_COEF fc 400→150Hz ⇒ 整段电平约 ×4。
//     实测（wb_voice10.txt，200s，MIC_SHIFT=17）：AGC 前 peak=1013/647，底噪 pk 静态 ≤107。
//     ⇒ ×4 后：说话 peak ≈ 2600~4000，底噪 pk ≈ 430。取 600：高于底噪上限、又绝不错过小声说话。
//     ⚠️ 切勿再凭"理论电平"上调此值。若日志显示 peak 长期贴近本门限，应调 MIC_SHIFT（增益），不是降本门限。
#define MIN_SPEECH_PEAK 600     // 录音后校验(去直流后峰值)，低于此值视为噪声/静音不上传。

// ===== 抗噪声：高通滤波 + 调制度门限（专门压制风扇/气流等常驻低频噪声）=====
// 风扇/气流噪声能量集中在低频(<100Hz)，人声基频男 85~180Hz / 女 165~255Hz，能量主要在 100~1000Hz。
// 1 极点高通(HP_COEF)切除低频隆隆声与直流偏置；
// 系数 a=(1-sin(2π·fc/fs))/(1+sin(2π·fc/fs))。@fs=8000：
//   ★★ 2026-10-14 修正：原 a=0.528f 反解是 fc≈400Hz —— 男声基频 85~180Hz、女声 165~255Hz
//     【全被削掉】，只剩谐波；而这个高通【连 VAD 的电平计算一起过】(见 .cpp 的 S_IDLE)，
//     等于先把语音能量削一遍再判断"有没有人说话"，是"说什么都没反应"的第二个放大器级根因。
//     风扇/气流在 <100Hz，切 150Hz 已足够 ⇒ a≈0.790（150Hz 处 -3dB，200Hz 仅 -1dB）。
#define HP_COEF           0.790f
// 调制度门限：把录音切成 64ms 帧算每帧 RMS，取“峰值帧/均值帧”比值 mod。
// 人声有字词间隔→mod 较高(>0.4)；稳态风扇/气流几乎无起伏→mod 极低(<0.2)。
// 当整体有能量(峰值≥MIN_SPEECH_PEAK)却 mod 极低时，判定为稳态噪声直接丢弃，
// 既不发给 ASR 占用网络，也不会把“嗯嗯嗯”当成问题挤掉真实语音。
#define MOD_NOISE         0.30f
#define ENV_ACTIVE_FLOOR  240.0f   // ★随电平 ×4 同步：60→240（仅用于"有声帧比"日志/辅助判定）

// ===== 交互 =====
#define CMD_TIMEOUT_MS    8000   // 唤醒后等待指令的超时（毫秒），超时自动退出监听
// ★ 2026-10-14：2000→1000，且改为【从播放真正结束】起算（见 voice_recognizer_task）。
//   旧值下唤醒后播“我在”（仅约 0.6s）麦克风却哑满 2s，用户紧接着说指令会被整句吞掉 —— 这是
//   “外面的语音不灵敏”的主因之一。播放期间另有 audio.isRunning() 兜底，本值只需覆盖喇叭余音。
#define TTS_COOLDOWN_MS   1000   // TTS 播报结束后麦克风静默冷却（防喇叭声音被拾取回授）
// 唤醒后进入“指令模式”多轮可连续下指令（见 CMD_TIMEOUT_MS）；被唤醒且这句没带指令时，复位冷却
// 的时机见 S_PROCESS —— 那里不再用“调用时刻+2s”覆盖，避免又一次制造聋窗。

// ===== 百度 API =====
#define BAIDU_API_KEY    "REPLACE_ME"
#define BAIDU_SECRET     "REPLACE_ME"

// ===== ASR 内存门槛（★ 2026-10-14j 新增）=====
// 实测（wb_cmd_diag2.txt）：本机内部堆长期只有 24~36KB，而 TLS 握手需要 ~40-50KB 连续块，
// 带这么点内存硬闯 TLS 只会 SHA/bignum OOM → PANIC 重启。故 ASR 前先判堆，不足就直接放弃。
// ⚠️ 这个值是"语音能不能用"的总开关。若日志里长期打印 "ASR 放弃：heap 过低"，
//    真正要查的是【谁把内部 DRAM 吃光了】（4G 常驻/LVGL/网络栈…），而不是下调本值。
#define ASR_HEAP_MIN     70000

// ===== 唤醒词 =====
// ⚠️ 本宏仅作文档说明，代码里未被引用！【真正生效的别名表】在 VoiceRecognizer.cpp 的 WAKE_WORDS[]：
//    "炬航助手"系列 18 条（炬/巨/具/聚/句/举/桔 × 航/行/杭 × 助手/助守）+ "大狗"系列 5 条。
//    启动时会打印 “[语音] 唤醒词别名 N 条” 用于确认板上固件版本。
#define WAKE_WORD        "炬航助手"

// ===== 版本 =====
// ★ 语音链路构建版本号。修改本文件后请同步 +1，启动横幅会打印它，用于区分"改了没生效"。
#define VREC_BUILD_VER   "20261014k"

// ===== API =====
void voice_recognizer_init(void);
void voice_recognizer_task(void);
// 文本转语音：把 txt 念出来（内部会设置 TTS 冷却，避免喇叭声被麦克风回授）。
// 供 do_cmd 与 ai_chat 共用；无 token 时自动跳过。
void tts_speak(const char* txt);

#ifdef __cplusplus
}
#endif
#endif
