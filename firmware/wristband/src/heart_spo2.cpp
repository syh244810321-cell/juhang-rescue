#include "heart_spo2.h"
#include "psram_alloc.h"    // 大缓冲统一分配（优先 PSRAM）
#include "qmc_compass.h"   // 复用 compass 对象：必要时把罗盘重新绑定到与传感器同一总线，避免外设1引脚冲突
#include <string.h>
MAX30105 particleSensor;
uint16_t heart_data = 0;
uint16_t spo2_data  = 0;
static bool spoInitDone = false;
static bool spoInitOk   = false;
// ESP32-S3（已启用 OPI PSRAM）I2C 的硬约束：
//   GPIO 33~37 是 PSRAM 数据/时钟引脚，绝对不能用 I2C 占用，否则会破坏显存（LVGL framebuffer 在 PSRAM）
//   → 屏幕花屏/疯狂闪烁 + 内存损坏 → 任务看门狗复位(TG1WDT_SYS_RST)。
//   因此【绝不碰 GPIO 37/36】，也不新建“同总线号”的 TwoWire 对象（框架会跳过缓冲分配 → NULL buffer 崩溃）。
//   本板唯一可用的 I2C 总线是外设1 @GPIO(20/21)，已被罗盘 qmcWire 初始化——直接复用 qmcWire 探测 0x57。
//   把 MAX3010x 的 SDA/SCL 并到罗盘所在的 20/21 两根线上即可（I2C 多设备共线）。
// ======================== 标定系数 ========================
// HR_CAL：同一手指、医用仪器 HR=78 时本模块原始读到 102 → 单点线性修正，仅供参考。
#define HR_CAL   (78.0f / 102.0f)   // ≈0.7647：把偏高的心率读数拉回真实值（仅用于峰值间隔回退估计；权威心率已改自相关周期，见下）
#define AC_HR_EMA_A      0.25f    // 自相关周期心率的 EMA 系数（每 500ms 刷新一次，平滑周期估计）
#define SPO2_RMS_MIN     80.0f    // ★2026-10-15b★ 血氧发布所需 IR 通道 AC 有效值下限（手背~30~50 过不了→血氧--，避免假低值）
// ⚠️ 原 SPO2_CAL (100/88) 已【删除】。
//    它是在「血氧算法存在致命 bug（读数其实只由两通道直流之比决定）」（见 maxim_algorithm.c 顶部）
//    的前提下标出来的，属于给错误数据打补丁 —— 保留它只会让伪值看起来"像那么回事"。
//    血氧标定已下移到 maxim_algorithm.c 的 A/B 系数，必须用医用血氧仪重新标定。
// ======================== 心率计算（动态阈值算法，移植自参考文档） ========================
// ⚠️ 滑窗长度必须按【时间】定，不是按点数拍脑袋。实测采样率 ≈100Hz（见下方 AC_WIN 说明）：
//    原来 32 点只有 0.32s —— 连一个心动周期（60bpm = 1s）都装不下，
//    窗内 max/min 只覆盖大半个脉搏波的一小段 → threshold_on/off 失去物理意义
//    → 噪声在阈值附近被反复穿越 → 峰值乱触发、HR 乱跳（实测桌面/腕背都是 102~146）。
//    128 点 @100Hz = 1.28s，可容纳 1~2 个完整心动周期（47~200bpm 都装得下一个周期）。
const int MAX_HISTORY = 128;
// 至少累计到这么多个“有效心跳”才把心率对外发布（heart_data），
// 避免没放手指/环境光误触发单个噪声心跳就立刻显示 100+ 的脏值。
#define HR_MIN_BEATS 3
// ============ 判定门限：改用「相对灌注指数 PI = AC/DC」（腕背 / 指尖通用） ============
// 背景：以下门限原先全部按【指尖】标定（指尖信号强 1~2 个数量级）：
//       旧 DC 硬门限 60000（RED_DC_FINGER_MIN）+ 旧 AC 绝对门限 150（AC_MIN_AMPLITUDE）。
//       换到腕背后回光弱、脉动弱 —— 腕背 DC 常只有 2~5 万、AC 常只有 20~80，
//       两道门都过不去 → heart_data / spo2_data 恒为 0，屏上永远显示 --。
// 改法：脉动判定改成与光强无关的相对量 PI = 窗口AC幅值 / DC基线
//       指尖 PI ≈ 1%~5% ｜ 腕背 PI ≈ 0.1%~0.5% ｜ 未佩戴(环境光) PI ≈ 0.01% 量级
//       再保留一个很低的绝对地板，只用来挡“完全没信号”和“纯噪声”。
// 调参指引：腕背仍测不到 → 先把 PI_MIN 降到 0.0003；若出现乱跳假值 → 升到 0.0015~0.002。
#define PI_MIN           0.0004f   // 相对门限：低于此认为无有效脉动（兜底，实测中基本不起作用，因绝对地板更严）
#define DC_CONTACT_MIN   2500      // 绝对地板：DC 高于此才算“有遮挡/佩戴”（旧指尖值 60000 对腕背过高）
// ★ AC 有效值地板（本轮实测后的【主判据】）★
// 实测：空载/对桌面 acR RMS≈45~77；手指按压 acR RMS≈122~511。
// ⚠️ 取 80（而非 100）是有意留安全边际：上面的 122 是由旧版 max-min(344) 换算来的估计，
//    真机 windowRms 实测值未必一致；门限卡在 100 会导致"手指压得稍轻就又被拦死"。
//    降到 80 后：手指(≈122+)稳过；桌面/腕背(≈77 上限)即使蹭过，也会被 rpk 判据拦下（桌面 rpk 仅 0.02）。
// 为什么它比 PI 好：PI = AC/DC 会被 DC 带着跑（DC 低 → PI 虚高，实测"对桌面"PI 反而 0.43%、
//   比腕背 0.13% 还高，完全不可用）。AC 的【绝对值】只反映脉动本身，与光强无关。
#define AC_RMS_MIN       30.0f     // 单位：ADC counts（18-bit 满量程 262143）
// ★ 2026-10-15：80→30，专为「手背 / 腕背」解锁。
//   手背回光比指尖弱 1~2 个数量级，AC 有效值只有 ~30~50（指尖 122~511），被旧门槛 80 直接拦死 → 永远显示 --。
//   降门槛【不会让空载误报】：空载 / 桌面没有准周期脉搏，rpk≈0.02 远低于 RPK_MIN，仍被最后一道 rpk 闸门拦下。
//   本门槛只放"有脉搏但幅度弱"的部位（手背）进来，最终是否发布仍由 rpk 决定。
#define AC_ABS_MIN       45        // 保留：max-min 的极低地板，只挡"完全没信号"
#define HR_USE_IR        1         // 峰值检测通道：0=RED(660nm) 1=IR(880nm，穿透深、受表皮色素影响小)
                                   // 腕背实测依据：PI_I 中位 0.131% 比 PI_R 0.093% 高约 39%；且 26 个被判
                                   // valid=0 的帧里有 21 帧 PI_I 是达标的 → 换 IR 同时提高幅度与有效率。
                                   // 若换 IR 后心率反而更乱 → 改回 0 重编（1 行）。
// ============ 信号断续容忍（腕背专项，第二轮） ============
// 实测现象：腕背 PI 会在“够”与“不够”之间来回跳（60s 内 26/120 帧被判无效，最长连续有效段只有 17 帧）。
// 旧逻辑只要有一帧判无效就立刻 heart_data=0 + beatsCount=0，
// 于是累计永远凑不满 HR_MIN_BEATS=3，屏幕只在极少数瞬间闪出数字、看上去就是“一直没数值”。
// 而手指一贴信号又强又稳，立即满足条件 → “手指一贴立马有数据”。
#define SIGNAL_HOLD_MS   1200      // 有效信号短暂丢失的容忍窗：保住 g_finger → SpO2 的 100 点缓冲不被中途清空
#define HR_HOLD_MS       5000      // 超过这么久没有任何有效心跳，才清空 heart_data（屏幕回到 --），视为真的摘下来
#define HR_REFRACTORY_MS 300       // 峰值不应期：生理上两次心跳至少间隔 ~300ms，抑制把噪声/二次波重复计成心跳
// ============ 自相关脉搏验证（2026-10-12 新增，仅诊断输出，暂不参与判定） ============
// 【为什么必须换判据】实测把模块对着桌面（完全无活体）时：
//   dc=104300  acR=151  acI=177  PI_R=0.145%  → 85/85 帧全部通过现有一切闸门，
//   HR 输出 68~139 乱跳、SpO2 恒定吐 92%。而同一套闸门下的腕背实测是
//   dc=152398  acR=141  PI_R=0.093% —— **两者在 DC/AC/PI 上完全重叠，桌面甚至更高**。
//   ⇒ 结论：DC 地板 / PI 相对门限 / AC 绝对地板 / 两通道相关性，四者都【没有判别力】。
// 【还推翻了上一轮的判断】上一轮把 corr(acR,acI)=0.931 当成"真实生理信号"的证据 —— 错。
//   桌面场景 corr 高达 0.999（比腕背还高）：MAX30102 是双 LED 共用一个光电二极管、一个 ADC、
//   一条光路，任何共模扰动（ADC 噪声 / DC 慢漂移 / 环境光纹波）都按固定比例同时进两个通道。
//   所以"两通道高度相关"只证明"同一个干扰源"，与"是否活体脉动"无关。
// 【桌面 AC 的实际成分】DC 线性漂移实测 -38.5 count/s → 1.28s 窗口贡献 ≈49；
//   其余 ~100 来自 18-bit ADC 噪声（32 点窗口 max-min ≈5σ）。两者相加正好=实测 151。
//   ⇒ 腕背的 141 与桌面的 151 成分相同，**没有任何证据表明腕背那份里含真实脉搏**
//     （这正好解释了为什么腕背 HR 也是 106~136 乱跳 —— 同样是噪声在触发阈值穿越）。
// 【唯一本质区别】活体组织里存在随心动周期的【准周期】脉动，死物没有。
//   自相关法：周期信号在延迟≈周期处出现显著峰；纯噪声的自相关在各延迟处都趋于 0（无峰）。
//   用「峰显著度 rel = 峰值 / 其它延迟均值」就能把两者分开。
// 先只打诊断、不改判定逻辑 —— 拿桌面 / 腕背 / 手指三组实测确认 rel 的判别力，再决定阈值。
// ⚠️ ★采样率认知修正（2026-10-12，实测）★
//   原以为 setup() 里 setSampleRate(100) + setFIFOAverage(4) 是「100Hz 采样 + 4 点平均 → FIFO 输出 25Hz」。
//   **实际不是**：SMP_AVE=4 只对每个样本做 4 次 ADC 平均（提 SNR），**不降输出速率**，
//   串口 [ACORR] 实测 fs = 93~100Hz（1 秒计满 93~100 个样本）。
//   ⇒ 所有「按 25Hz 折时间」的常量都要按 100Hz 重算，本轮统一修正。
// 窗长：自相关要看清一个周期，窗内至少装 6~8 个心动周期（最低心率 30bpm = 2s/周期 → 需 ≥12~16s）。
//   取 1024 点 @100Hz = 10.2s（覆盖 5~10 个心动周期），同时让 dMax 能到 200（30bpm@100Hz），
//   不再被 N/2 钳死。（原 200 点 @100Hz 只有 2s，dMax 被钳到 100 = 心率下限被截成 60bpm。）
#define AC_WIN      1024  // 自相关观测窗点数（≈10.2s @100Hz）
#define AC_MA_SEC   1     // 去趋势用的移动平均窗长（秒）：压掉 DC 慢漂移（<~1Hz），保留脉搏（1~3Hz）
// ★ 脉搏质量门限（本轮新增，接入判定）★
// rpk = 自相关在 τ≈心动周期处的归一化峰值。这是目前【唯一】能把「有脉搏」与「无脉搏」分开的量：
//     直流地板 / PI 相对门限 / AC 绝对地板 / 两通道相关性 —— 这四者桌面与腕背完全重叠，无判别力。
//     纯噪声（对着桌面/空气）各延迟自相关都趋 0，rpk ~0.1；准周期脉搏在 τ≈周期处显著（实测 0.19~0.38）。
#define RPK_MIN       0.10f    // 低于此认为「没有准周期脉搏」→ 不发布 HR/SpO2，屏幕显示 --
// ★ 2026-10-15：0.15→0.10，给「手背」等弱信号更多冗余。
//   真脉搏 rpk 实测 0.19~0.38；本值取 0.10（而非 0.15）专门兜住"手背信号弱、自相关峰被噪声抖到 0.12~0.18"的边界帧。
//   下限仍远高于空载 rpk≈0.02，故空载 / 桌面不会误报；代价是运动 / 低频扰动伪影偶发可能漏进来（真机验证后若乱跳再上调）。
                               // ★ 安全边际 ★ 实测真脉搏下沿 0.19，取 0.15 而非 0.18，防"压轻一点就擦线不过"。
                               // ★ 2026-10-12 实测校正 ★ 原设 0.35 是**凭空按理论值拍的**，实测真脉搏只有
                               //   0.19~0.38（窗口 10.2s 里混着呼吸调制+心率变异，周期成分只占总能量 ~22%），
                               //   于是连手指都被拦死（用户报"放哪里都测不出"）。实测四模式：
                               //     手指按压 d=71  rpk 0.19~0.38  ← 真脉搏
                               //     纯噪声   d=132 rpk 0.016~0.031
                               //     低频扰动 d=108 rpk 0.12~0.16   ┐ 与真脉搏下沿重叠，
                               //     低频扰动 d=187 rpk 0.14~0.19   ┘ 单靠 rpk 分不干净
                               //   故 rpk 只作辅助判据（配合下方 AC_RMS_MIN 使用）。
#define RPK_STALE_MS  3000UL   // rpk 超过这么久没刷新（如采样卡住）即视为失效
#define RPK_EMA_A     0.3f     // rpk 的 EMA 平滑系数：单帧 rpk 波动大（实测同场景 0.117→0.163），
                               // 直接用单帧值判会导致 valid 频繁抖动，平滑后才稳定。
// ★ 2026-10-14k：以下三块大缓冲从 .bss 静态数组改为【PSRAM 动态分配】，
//   理由同 VoiceRecognizer 的 g_pre（内部 DRAM 只剩 84KB，TLS 门槛 70KB，属擦线通过）。
//   合计腾出约 14.3KB 内部 DRAM。访问频率 100Hz、不在中断里，PSRAM 延迟无影响。
static int32_t*     acBuf = NULL;    // 原始样本环形缓冲（PSRAM，存 HR_USE_IR 所选通道）
// acAnalyze 的工作缓冲（原先为函数内 static，同样搬去 PSRAM）
static float*       acAbY   = NULL;  // [AC_WIN]
static float*       acAbPre = NULL;  // [AC_WIN+1] 前缀和
static float*       acAbR   = NULL;  // [AC_WIN/2+2] 自相关
static int          acIdx  = 0;      // 下一个写入位置
static int          acFill = 0;      // 已累积样本数（到 AC_WIN 封顶）
static uint32_t     acSampleCnt = 0; // 采样计数（用于实测真实采样率）
static unsigned long acFsMs = 0;     // 采样率测量窗口起点
static uint32_t     acFs = 0;        // 实测采样率（Hz）—— 自相关算 HR 必须知道真实采样率
// 最近一次自相关的归一化峰值 rpk(0~1) 与时间戳 —— 用于「准周期脉搏」判别（见 acAnalyze）
static float         g_acRpk   = 0.0f;
static float         g_acRpkEma = 0.0f;  // rpk 的 EMA（判定实际用这个，抗单帧抖动）
static unsigned long g_acRpkMs = 0;
static float         g_spo2R   = 0.0f;   // 最近一次血氧算出的 R 比值（来自 maxim_algorithm.c）
static float         g_acHrEma = 0.0f;   // ★2026-10-15b★ 自相关周期折算心率的 EMA —— 权威心率估计（免疫漏检/重数心跳）
static float         g_rmsI    = 0.0f;   // 最近一次 IR 通道 AC 有效值（供血氧质量门控）

// 取窗口内 max-min（脉动 AC 幅值的粗估，仅用于打印诊断）
static int windowAmp(const int* w, int n)
{
    if (n <= 0) return 0;
    int mn = 999999, mx = 0;
    for (int i = 0; i < n; i++) { if (w[i] < mn) mn = w[i]; if (w[i] > mx) mx = w[i]; }
    return mx - mn;
}
// ★ 窗口 AC 的【有效值 RMS】（去均值后的标准差）—— 2026-10-12 实测后的主判据 ★
// 为什么不用 max-min：max-min 由窗口内**单个**极值点决定，一个 ADC 毛刺就能把它抬高几十 counts，
//   而腕背/手指的脉动只有几百 counts 时，毛刺影响很大。RMS 把能量摊到全部 128 点，天然抗毛刺。
// 实测依据（2026-10-12 串口，128 点窗口）：
//   空载/对桌面  acR(max-min)=128~219 → RMS≈45~77
//   手指按压     acR(max-min)=344~1447 → RMS≈122~511
//   两者相差 2~7 倍，是本次实测中【唯一分离干净】的量。
static float windowRms(const int* w, int n)
{
    if (n <= 0) return 0.0f;
    double sum = 0;
    for (int i = 0; i < n; i++) sum += w[i];
    const double mean = sum / (double)n;
    double var = 0;
    for (int i = 0; i < n; i++) { const double dv = (double)w[i] - mean; var += dv * dv; }
    return (float)sqrt(var / (double)n);
}
static int  history[MAX_HISTORY];        // RED 通道滑窗
static int  historyIndex = 0;
static int  historyCount = 0;
static int  irHistory[MAX_HISTORY];      // IR 通道滑窗（用于对比两通道灌注指数，决定 HR_USE_IR）
static int  irHistoryIndex = 0;
static int  irHistoryCount = 0;
static float beatsHistory[MAX_HISTORY];
static int  beatsIndex = 0;
static int  beatsCount = 0;
static bool beat = false;
static unsigned long t_start = 0;
static bool g_finger = false;
static unsigned long g_lastValidMs = 0;   // 最后一次“判定有效”的时间（用于断续容忍，见 SIGNAL_HOLD_MS）
static unsigned long g_lastBeatMs  = 0;   // 最后一次检出心跳的时间（用于不应期）
static uint8_t       g_gateMask = 0xFF;   // 2026-10-15 诊断：各闸门通过情况（bit0=DC,1=PI,2=RMS,3=maxmin,4=rpk；1=过 0=拦）
// ======================== LED 自动增益（解决“贴太紧测不出、留点距离才测得出”） ========================
// 根因：指尖反射式 PPG 中，贴合越紧/距离越近 → 返回光越强 → RED 直流基线越高；
//       过强时 ADC 趋近饱和，脉动 AC 被压平(~0) → 被 AC 门限误判“未放指”而清零。
// 解法：实时盯 RED 直流基线做自动增益——基线过高(趋近饱和)就降 LED 电流，过低(偏暗)就升电流，
//       让不同贴合松紧/距离都落在线性区，贴紧也能测。判定基于直流基线本身，不依赖 g_finger，
//       故即使已饱和(g_finger=false)也能靠降电流解除饱和、恢复脉动。
// 腕背专项调整：腕背回光比指尖弱得多，故「初值调高、步长加大、间隔缩短、偏暗门限下调」。
// 原参数（初值 0x1F=31 / 每 700ms 只 +3 / 偏暗门限 40000）在腕背上要 ~52 秒才推得动电流，
// 而且目标窗口下限 40000 比腕背 DC 还高 → 会一直顶到满电流仍判“偏暗”，白等。
#define LED_MIN     0x02   // 最低 LED 电流（贴太紧光耦极强时须降到极低才能脱离饱和；0x02 仍可用）
#define LED_MAX     0xFF   // 最高 LED 电流
#define RED_DC_SAT  200000 // 直流基线高于此值（18-bit 满量程 262143）视为过强/饱和 → 降电流（提前介入留余量）
#define RED_DC_DIM   45000 // 直流基线低于此值视为偏暗 → 升电流（★ 2026-10-15：20000→45000，专治手背）
//   手背回光弱，DC 常只有 2~4 万，旧值 20000 因"DC 不 < 20000"导致 LED 一直停在初值 0x7F 不上推 → 信号更弱。
//   提到 45000：只要 DC<4.5 万（含手背 / 腕背 / 轻贴手指）就持续推高 LED 直到上限 0xFF，把回光尽量拉满。
//   强压手指 DC 会 >4.5 万自动停推，且 RED_DC_SAT=200000 仍兜底防饱和，指尖逻辑不受影响。
#define LED_INIT    0x7F   // 初始 LED 电流（旧值 0x1F=31 太暗）；自动增益仍会按实际回光上下修正
#define LED_STEP    6      // 每次调整步长（旧值 +3 太慢）
#define LED_ADJ_MS  400    // 调整间隔 ms（旧值 700ms）
static uint8_t g_ledAmp   = LED_INIT;  // 当前 LED 电流，由自动增益微调
static int     g_dcEma    = 0;         // 直流基线 EMA（自动增益 + 佩戴判定共用，旧名 g_redDCEma）
static unsigned long g_ledAdjMs = 0;   // 上次调整 LED 电流的时间
// ======================== 佩戴 / 接触检测 ========================
// 旧实现：用“DC 基线 > 60000”判定“有手指遮挡”。该阈值只对指尖成立 ——
//        腕背 DC 常低于 60000 → 永远判“未佩戴” → 心率血氧全部被清零。已废弃。
// 现改为两条同时成立才算“佩戴且有有效脉动”：
//   ① DC_CONTACT_MIN（很低的绝对地板）挡住“完全没遮挡 / 模块没接”；
//   ② PI_MIN（相对灌注指数）挡住环境光与静态噪声 —— PI 与光强无关，
//      环境光再强也堆不出稳定的周期性脉动，所以它比旧的绝对 DC 门限更耐部位差异。
static bool g_fingerDc = false;   // 是否检测到“有遮挡 / 佩戴”（仅 DC 绝对地板）
// ======================== 血氧计算（官方 maxim 算法，仅取血氧） ========================
#define SPO2_BUFFER_SIZE 100
static uint32_t irBuffer[SPO2_BUFFER_SIZE];
static uint32_t redBuffer[SPO2_BUFFER_SIZE];
static float spo2History[10];
static int  spo2Index = 0;
static int  spo2Count = 0;
// 探测某 I2C 总线上的目标地址是否有设备应答（单地址探测，不扫全总线，避免干扰其它从机）
static bool probeAddr(TwoWire& w, uint8_t addr)
{
    w.beginTransmission(addr);
    return w.endTransmission() == 0;
}
void spo2_init()
{
    if (spoInitDone) return;
    spoInitDone = true;
    // ★ 2026-10-14k：把三块大工作缓冲分配到 PSRAM（省内部 DRAM，让给 ASR/遥测的 TLS 握手）
    acBuf   = (int32_t*)psram_alloc(sizeof(int32_t) * AC_WIN);
    acAbY   = (float*)  psram_alloc(sizeof(float)   * (AC_WIN + 1));
    acAbPre = (float*)  psram_alloc(sizeof(float)   * (AC_WIN + 1));
    acAbR   = (float*)  psram_alloc(sizeof(float)   * (AC_WIN / 2 + 2));
    if (acBuf) memset(acBuf, 0, sizeof(int32_t) * AC_WIN);
    Serial.printf("[SPO2] 工作缓冲 acBuf@%p y@%p pre@%p r@%p（0x3C 开头=PSRAM）\n",
                  (void*)acBuf, (void*)acAbY, (void*)acAbPre, (void*)acAbR);
    // ★ 2026-10-15 版本标：手背解锁（AC_RMS_MIN=30 / RPK_MIN=0.10 / RED_DC_DIM=45000）。
    //   抓串口看到这一行即代表新固件已上板；看不到则说明烧的还是旧版。
    Serial.printf("[SPO2] 闸门 v20261015b(自相关权威心率+血氧质量门控): AC_RMS_MIN=%.0f RPK_MIN=%.2f RED_DC_DIM=%d LED_INIT=0x%02X HR_USE_IR=%d\n",
                  AC_RMS_MIN, RPK_MIN, RED_DC_DIM, (unsigned)g_ledAmp, (int)HR_USE_IR);
    // 本板唯一可用 I2C 总线 = 罗盘用的外设1 @GPIO(20/21)。直接复用 qmcWire 对象探测 0x57，
    // 绝不新建同总线对象、绝不碰 GPIO 37/36（PSRAM 引脚，会毁显存导致闪屏/看门狗复位）。
    TwoWire* bus = nullptr;
    if (probeAddr(qmcWire, 0x57)) {
        bus = &qmcWire;
    }
    if (!bus) {
        return;
    }
    if (!particleSensor.begin(*bus)) {
        return;
    }
    // 配置对齐参考文档：100Hz 采样 + 4 点采样平均，红光+红外双 LED，18-bit 脉宽保证血氧比值精度。
    // ⚠️ 实测更正：SMP_AVE=4 只是对每个样本做 4 次 ADC 平均（提 SNR），**输出速率仍是 100Hz**
    //    （串口 [ACORR] 实测 fs=93~100）。原注释写的「FIFO 输出 25Hz」是错的，
    //    据此推算的 AC_WIN / MAX_HISTORY 等时间常量已全部按 100Hz 修正。
    particleSensor.setup();
    particleSensor.setPulseAmplitudeRed(g_ledAmp);
    particleSensor.setPulseAmplitudeIR(g_ledAmp);
    // ⚠️ 本模块实测为 MAX30102：**没有绿光 LED**。setPulseAmplitudeGreen() 写的是 MAX30105 独有的
    //    寄存器 0x0E（在 30102 上是保留位），写进去不产生任何效果。
    //    即：腕背无法靠「绿光 525nm 调制深度大」这条手表惯用路线提信噪比 —— 保留此调用仅为了兼容 30105 板。
    particleSensor.setPulseAmplitudeGreen(0x00);
    particleSensor.setSampleRate(100);
    particleSensor.setFIFOAverage(4);
    particleSensor.enableDIETEMPRDY();
    // 清空缓冲
    for (int i = 0; i < MAX_HISTORY; i++) { history[i] = 0; beatsHistory[i] = 0; }
    for (int i = 0; i < SPO2_BUFFER_SIZE; i++) { irBuffer[i] = 0; redBuffer[i] = 0; }
    for (int i = 0; i < 10; i++) spo2History[i] = 0;
    t_start = micros();
    spoInitOk = true;
}
// 动态阈值心率检测：在所选通道最近 MAX_HISTORY 个样本（128 点 @100Hz = 1.28s）上求 min/max，
// 上升阈值 3/4、下降阈值 1/2 做滞回，统计峰间隔求 BPM（40~200 有效）。
// 腕背适配：把“指尖绝对门限”换成“DC 绝对地板 + 相对灌注指数 PI”，并同时维护 IR 通道窗口供对比。
static void calculateHeartRate(int red_reading, int ir_reading)
{
    const int hrSample = HR_USE_IR ? ir_reading : red_reading;   // 峰值检测走哪个通道
    if (hrSample < 200) {            // 传感器无信号 / 完全未连接
        g_finger   = false;
        g_fingerDc = false;
        heart_data = 0;
        beatsCount = 0;              // 清空历史，重新佩戴时从零累计，避免旧心跳污染
        beatsIndex = 0;
        t_start    = micros();       // 复位计时基准，防止下次佩戴首个间隔异常
        return;
    }
    // —— 佩戴判定（DC 绝对地板，不再用指尖的 60000 高门限）——
    g_dcEma    = (g_dcEma == 0) ? hrSample : (g_dcEma * 7 + hrSample) / 8;
    g_fingerDc = (g_dcEma >= DC_CONTACT_MIN);
    // 两个通道各维护一个 MAX_HISTORY 点滑窗（=128 点 @100Hz = 1.28s；IR 窗用于诊断对比，供改 HR_USE_IR 决策）
    // 预热：首个样本先把整个窗口填满同一个值，否则窗口里混着初始 0 会让
    // 第一帧的 AC 幅值虚高成上万（实测上电首帧 acR=11748 / PI=11%，纯属窗口未预热）。
    if (historyCount == 0) { for (int i = 0; i < MAX_HISTORY; i++) history[i] = red_reading; }
    if (irHistoryCount == 0) { for (int i = 0; i < MAX_HISTORY; i++) irHistory[i] = ir_reading; }
    history[historyIndex] = red_reading;
    historyIndex = (historyIndex + 1) % MAX_HISTORY;
    if (historyCount < MAX_HISTORY) historyCount++;
    irHistory[irHistoryIndex] = ir_reading;
    irHistoryIndex = (irHistoryIndex + 1) % MAX_HISTORY;
    if (irHistoryCount < MAX_HISTORY) irHistoryCount++;
    // 关键：必须“有遮挡(DC) + 相对灌注够大(PI) + 绝对幅值过噪声地板”三条同时成立才认作有效信号，
    // 任一不满足即清零且不发布，避免把环境光/静态噪声误算成假心率（如 125）。
    const int   hrAmp = windowAmp(HR_USE_IR ? irHistory : history,
                                  HR_USE_IR ? irHistoryCount : historyCount);
    const float hrRms = windowRms(HR_USE_IR ? irHistory : history,
                                  HR_USE_IR ? irHistoryCount : historyCount);
    // ⚠️ 变量名不能叫 PI —— Arduino.h 里有 #define PI 3.14159…，会直接编译失败
    const float piPerf = (g_dcEma > 0) ? ((float)hrAmp / (float)g_dcEma) : 0.0f;
    // ★ 脉搏质量双判据（2026-10-12 实测后重设）★
    //   ① AC_RMS_MIN —— 主判据。实测空载 RMS 45~77 / 手指 122~511，分离干净，且 AC 绝对值与光强无关
    //      （PI=AC/DC 会被 DC 带着跑：实测"对桌面"PI 0.43% 竟高于腕背 0.13%，所以 PI 只能当兜底）。
    //   ② rpk EMA —— 辅助判据。排除"AC 大但纯属扰动、无周期"的情况（摩擦、运动伪影）。
    //   ⚠️ 不能只用 rpk：实测真脉搏(0.19~0.38) 与低频扰动(0.12~0.19) 区间重叠，分不干净。
    //   旧版本"对着桌面也有数"是因为只查 DC/PI/AC 三者，而这三者对活体/死物完全没有判别力。
    const bool rpkOk = (g_acRpkEma >= RPK_MIN) && (g_acRpkMs != 0) &&
                       ((millis() - g_acRpkMs) <= RPK_STALE_MS);
    // ★ 2026-10-15 诊断：记录是哪一道闸门把信号挡在外面（1=通过 0=拦），供串口日志判读"为什么没数"。
    g_gateMask = ((uint8_t)g_fingerDc << 0) | ((uint8_t)(piPerf >= PI_MIN) << 1) |
                 ((uint8_t)(hrRms >= AC_RMS_MIN) << 2) | ((uint8_t)(hrAmp >= AC_ABS_MIN) << 3) |
                 ((uint8_t)rpkOk << 4);
    if (!g_fingerDc || piPerf < PI_MIN || hrRms < AC_RMS_MIN ||
        hrAmp < AC_ABS_MIN || !rpkOk) {
        // 腕背专项：不再“一帧无效就全部清零”。
        // 实测腕背 60s 内有 26/120 帧会被判无效（PI 在门限附近来回跳），
        // 旧逻辑每次掉帧都 heart_data=0 + beatsCount=0 → 永远凑不满 HR_MIN_BEATS=3，
        // 屏幕只在极少数瞬间闪出数字，看起来就是“一直没数值”；而手指信号又强又稳所以一贴就有。
        // 现在分两档容忍：
        //   ① g_finger（喂 SpO2 的 100 点连续缓冲）→ 容忍 SIGNAL_HOLD_MS，别被零点几秒的掉帧打断；
        //   ② heart_data / beatsCount（屏幕显示）→ 容忍 HR_HOLD_MS，避免数字频繁闪断。
        const unsigned long nowMs = millis();
        if (g_lastValidMs == 0 || (nowMs - g_lastValidMs) > SIGNAL_HOLD_MS) {
            g_finger = false;
        }
        if (g_lastValidMs == 0 || (nowMs - g_lastValidMs) > HR_HOLD_MS) {
            heart_data = 0;
            beatsCount = 0;          // 真的摘下来了才清空累计
            beatsIndex = 0;
        }
        // 不清窗口：信号一旦恢复，环形窗口很快被新脉动样本覆盖，可快速重建
        return;
    }
    g_finger = true;
    g_lastValidMs = millis();
    // 在所选通道的窗口上取 min/max 做滞回阈值
    int minima = 999999, maxima = 0;
    {
        const int* w = HR_USE_IR ? irHistory : history;
        const int  n = HR_USE_IR ? irHistoryCount : historyCount;
        for (int i = 0; i < n; i++) {
            if (w[i] < minima) minima = w[i];
            if (w[i] > maxima) maxima = w[i];
        }
    }
    const int threshold_on  = (minima + maxima * 3) / 4;
    const int threshold_off = (minima + maxima) / 2;
    // 不应期：真实心跳间隔不会短于 ~300ms（对应 200bpm）。低灌注时噪声波动容易在阈值附近
    // 反复穿越，没有不应期就会把一次脉搏或噪声数成好几次 → 心率虚高（实测出现过 121~136 的假值）。
    if (!beat && hrSample > threshold_on &&
        (millis() - g_lastBeatMs) >= HR_REFRACTORY_MS) {
        beat = true;
        g_lastBeatMs = millis();
        unsigned long now = micros();
        float t_s = (now - t_start) / 1000000.0;
        if (t_s > 0.1) {
            float bpm = 60.0f / t_s;
            float bpm_cal = bpm * HR_CAL;          // 先标定再判定/取中位，保证 heart_data 直接是校准后值
            if (bpm_cal >= 40 && bpm_cal <= 200) {
                beatsHistory[beatsIndex] = bpm_cal;
                beatsIndex = (beatsIndex + 1) % MAX_HISTORY;
                if (beatsCount < MAX_HISTORY) beatsCount++;
                // 样本不足（未满 HR_MIN_BEATS 个有效心跳）时不对外发布，heart_data 保持 0，
                // 这样 chart 模块会判定“没测到值”而显示 "--"，不会一上来就蹦出 100+。
                if (beatsCount >= HR_MIN_BEATS) {
                    // ★2026-10-15b★ 权威心率改用自相关周期估计（见下方 g_acHrEma），峰值间隔法仅作回退。
                    //   自相关拿 10s 数据积分，对漏检/重数心跳免疫，直接给真实周期（手背不再翻倍成 140~150）。
                    if (g_acHrEma >= 40.0f && g_acHrEma <= 200.0f) {
                        int v = (int)round(g_acHrEma);
                        if (v > 220) v = 220;          // 合理性钳位，防极端值
                        if (v < 30)  v = 30;
                        heart_data = (uint16_t)v;
                    } else {
                        // 回退：自相关尚未收敛（开机前约 10s）时用峰值间隔中位（仍带 HR_CAL 补偿）
                        float tmp[MAX_HISTORY];
                        for (int i = 0; i < beatsCount; i++) tmp[i] = beatsHistory[i];
                        for (int i = 1; i < beatsCount; i++) {     // 插入排序（元素极少，开销可忽略）
                            float key = tmp[i];
                            int j = i - 1;
                            while (j >= 0 && tmp[j] > key) { tmp[j + 1] = tmp[j]; j--; }
                            tmp[j + 1] = key;
                        }
                        int v = (int)round(tmp[beatsCount / 2]);
                        if (v > 220) v = 220;
                        if (v < 30)  v = 30;
                        heart_data = (uint16_t)v;
                    }
                } else {
                    heart_data = 0;
                }
            }
        }
        t_start = now;
    }
    if (beat && hrSample < threshold_off) beat = false;
}
// 血氧：100 点环形缓冲填满后调用官方 maxim 算法（仅取血氧，心率结果忽略）。
static void calculateSPO2(int red, int ir)
{
    static int  bufferIndex = 0;
    static bool bufferFull  = false;
    // 门控比心率显示更严格：血氧要靠连续 100 点（1s）波形算 R 比值，
    // 混进哪怕 0.3s 的噪声段都会把 R 带偏。旧逻辑用 g_finger（容忍窗 1200ms），
    // 等于允许 1.2s 的噪声灌进缓冲 → 这正是「摘下来 / 对着桌面也能凑出个血氧」的通道。
    // 现在要求「最近 300ms 内确实有通过全部闸门（含 rpk 脉搏判别）的有效帧」。
    const bool spo2Fresh = g_finger && g_lastValidMs != 0 &&
                           ((millis() - g_lastValidMs) <= 300UL);
    if (!spo2Fresh) {
        bufferIndex = 0;
        bufferFull  = false;
        spo2Count   = 0;
        spo2_data   = 0;
        return;
    }
    // ★2026-10-15b★ 血氧质量门控：R 比值法在低灌注（手背）下严重偏倚，
    //   手背 IR 通道 AC 有效值仅 ~30~50（指尖 122~511）→ 偏低时算出的血氧是伪低值（实测 80 多）。
    //   救援场景「假低血氧」比「没数据」更危险 → 低于 SPO2_RMS_MIN 直接显示 --。
    if (g_rmsI < SPO2_RMS_MIN) {
        bufferIndex = 0; bufferFull = false; spo2Count = 0; spo2_data = 0;
        return;
    }
    redBuffer[bufferIndex] = red;
    irBuffer[bufferIndex]  = ir;
    bufferIndex++;
    if (bufferIndex >= SPO2_BUFFER_SIZE) { bufferIndex = 0; bufferFull = true; }
    if (!bufferFull) return;
    int32_t spo2Calc = 0, hrCalc = 0;
    int8_t  spo2ValidCalc = 0, hrValidCalc = 0;
    maxim_heart_rate_and_oxygen_saturation(
        irBuffer, SPO2_BUFFER_SIZE,
        redBuffer,
        &spo2Calc, &spo2ValidCalc,
        &hrCalc, &hrValidCalc);
    g_spo2R = g_spo2Ratio;      // 记录 R 比值，供串口打印 / 日后标定
    // 不再乘 SPO2_CAL —— 算法已修正，标定改为 maxim_algorithm.c 里的 A/B 系数（需医用血氧仪标定）。
    // 下限抬到 80：正常人体 SpO2 极少低于 90；80 以下的读数在当前信号质量下几乎必然是伪值，
    // 宁可显示 --，也不要给出一个会让救援误判的假数字。
    if (spo2ValidCalc == 1 && spo2Calc >= 80 && spo2Calc <= 100) {
        spo2History[spo2Index] = (float)spo2Calc;
        spo2Index = (spo2Index + 1) % 10;
        if (spo2Count < 10) spo2Count++;
        float sum = 0;
        for (int i = 0; i < spo2Count; i++) sum += spo2History[i];
        int v = (int)round(sum / spo2Count);
        if (v > 100) v = 100;
        if (v < 0)   v = 0;
        spo2_data = (uint16_t)v;
    }
}
// ======================== 自相关脉搏验证（诊断用，不参与判定） ========================
// 输入：acBuf 里的最近 AC_WIN 个原始样本（环形，按时间顺序读出）。
// 输出：dPeak=自相关峰所在延迟(样本数)  rel=峰显著度(归一化峰值/其它延迟均值)
//       hrAc=由峰延迟折算的心率(bpm)    rmaxRaw=归一化自相关峰值(0~1)
// 步骤：① 去趋势（减 1s 滑动平均，压掉 DC 慢漂移）② 去均值 ②b 除以 lag0 能量归一化
//       ③ 在心率 30~240bpm 对应的延迟区间算自相关 ④ 取峰 + 算显著度
// 判读：rpk(=归一化峰值) 越大越可能是真脉搏。纯噪声（如对着桌面）rpk ~0.1；准周期脉搏 rpk 0.5~0.9。
static void acAnalyze(int* dPeak, float* rel, int* hrAc, float* rmaxRaw)
{
    *dPeak = -1; *rel = 0.0f; *hrAc = 0; *rmaxRaw = 0.0f;
    if (acFs < 5)   return;      // 采样率还没测出来
    if (acFill < AC_WIN) return; // 缓冲未满，等
    const int N = AC_WIN;
    // ★ 2026-10-14k：工作缓冲已改为 PSRAM 动态分配（见 spo2_init）
    if (!acBuf || !acAbY || !acAbPre || !acAbR) return;   // 分配失败则自相关功能静默停用
    float* y   = acAbY;
    float* pre = acAbPre;
    float* r   = acAbR;
    // 按时间顺序读出环形缓冲（起点 = 最旧的样本）
    const int start = (acIdx - (acFill % AC_WIN) + AC_WIN) % AC_WIN;
    pre[0] = 0.0f;
    for (int i = 0; i < N; i++) {
        const float v = (float)acBuf[(start + i) % AC_WIN];
        y[i] = v;
        pre[i + 1] = pre[i] + v;
    }
    // ① 去趋势：减去 1 秒滑动平均，压掉 DC 慢漂移（实测桌面 -38.5 count/s ≈ 脉搏同量级，必须去）
    int ma = (int)acFs * AC_MA_SEC;
    if (ma < 3)       ma = 3;
    if (ma > N / 2)   ma = N / 2;
    for (int i = 0; i < N; i++) {
        int a = i - ma / 2; if (a < 0)     a = 0;
        int b = i + ma / 2; if (b > N - 1) b = N - 1;
        y[i] -= (pre[b + 1] - pre[a]) / (float)(b - a + 1);
    }
    // ② 去均值
    float mu = 0.0f;
    for (int i = 0; i < N; i++) mu += y[i];
    mu /= (float)N;
    for (int i = 0; i < N; i++) y[i] -= mu;
    // ②b ★归一化基准（本轮修的 bug）★
    //   归一化自相关 r(τ) = Σ y[i]·y[i+τ] / Σ y[i]²   → |r| ≤ 1。
    //   原来漏了这一步 → r 带「平方量纲」，纯噪声下分母(其它延迟均值)本就是 0 附近，
    //   被下限钳到 1e-6 后 rel = 峰值/1e-6 直接爆成 2.7e8（实测桌面场景整行不可读）。
    //   归一化后：纯噪声各延迟 ≈0、起伏 ~1/√(N-d)≈0.03；准周期脉搏在 τ≈周期处 ≈0.5~0.9。
    float e0 = 0.0f;
    for (int i = 0; i < N; i++) e0 += y[i] * y[i];
    e0 /= (float)N;                          // = 窗口方差（信号总能量）
    if (e0 < 1e-6f) return;                  // 完全无波动（死信号），无统计意义
    const float inv0 = 1.0f / e0;
    // ③ 延迟范围：心率 30~240 bpm（d = fs * 60 / bpm）
    int dMin = (int)((float)acFs * 60.0f / 240.0f);
    int dMax = (int)((float)acFs * 60.0f / 30.0f);
    if (dMin < 2)      dMin = 2;
    if (dMax > N / 2)  dMax = N / 2;         // 延迟超过半窗后重叠样本太少，估计不可靠
    if (dMax <= dMin + 2) return;
    float best = -1e30f, sum = 0.0f;
    int   bestD = -1, cnt = 0;
    for (int d = dMin; d <= dMax; d++) {
        float s = 0.0f;
        for (int i = 0; i + d < N; i++) s += y[i] * y[i + d];
        s /= (float)(N - d);                 // 按重叠点数取平均
        s *= inv0;                           // ★归一化 → 真正的自相关系数
        r[d] = s;
        sum += s; cnt++;
        if (s > best) { best = s; bestD = d; }
    }
    // ★2026-10-15b★ 抗谐波锁定：尖峰状脉搏波有时 2d 处相关略高于 d 处 → 选「最小延迟的强峰」作为基频周期，
    //   避免把心率估成真实值的 1/2（即翻倍虚高，正是手背 140~150 的根因）。阈值取全局峰的 70%。
    int fundD = bestD;
    if (best > 0.0f) {
        const float thr = best * 0.7f;
        for (int d = dMin; d <= bestD; d++) {
            if (r[d] >= thr) { fundD = d; break; }
        }
    }
    // ④ 噪声基底 = 除峰值外其余延迟的均值。
    //   归一化后纯噪声基底理论值 ≈0；留 0.02 下限防除零。
    //   判据以 rpk（归一化峰值，绝对量，有物理含义）为主，rel 为辅：
    //     真脉搏  rpk 0.5~0.9 → rel 10~45
    //     纯噪声  rpk ~0.1    → rel ~5（175 个延迟里取最大，随机起伏也有 3σ≈0.1）
    float base = (cnt > 1) ? ((sum - best) / (float)(cnt - 1)) : 0.0f;
    if (base < 0.02f) base = 0.02f;
    *rmaxRaw = (fundD > 0) ? r[fundD] : best;   // 取基频峰的归一化值作为 rpk（与 RPK_MIN 判据一致）
    *dPeak   = fundD;
    *rel     = (*rmaxRaw > 0.0f) ? (*rmaxRaw / base) : 0.0f;
    if (fundD > 0 && acFs > 0) *hrAc = (int)(60.0f * (float)acFs / (float)fundD + 0.5f);
}
// 主循环每轮调用：排 FIFO、实时算心率、缓冲满算血氧。
void spo_read_raw()
{
    if (!spoInitDone || !spoInitOk) return;
    static unsigned long lastRead = 0;
    if (millis() - lastRead < 10) return;   // 限流到 ~100Hz
    lastRead = millis();
    int lastRed = 0, lastIr = 0;
    int avail = 0;
    particleSensor.check();
    while (particleSensor.available()) {
        int red = particleSensor.getFIFORed();
        int ir  = particleSensor.getFIFOIR();
        particleSensor.nextSample();
        lastRed = red; lastIr = ir; avail++;
        // 原始样本入自相关缓冲（存 HR_USE_IR 所选通道），供 [ACORR] 周期性验证
        if (acBuf) {                                   // ★PSRAM 分配失败则跳过往自相关缓冲写入
            acBuf[acIdx] = HR_USE_IR ? ir : red;
            acIdx = (acIdx + 1) % AC_WIN;
            if (acFill < AC_WIN) acFill++;
        }
        acSampleCnt++;
        calculateHeartRate(red, ir);
        calculateSPO2(red, ir);
    }
    // LED 自动增益：根据直流基线调节电流，使贴合松紧 / 距离 / 部位（指尖、腕背）不同都落在线性区。
    // 用 g_dcEma（在 calculateHeartRate 里已更新）判定，不依赖 g_finger ——
    // 即使贴太紧已饱和(g_finger=false)也能靠降电流解除饱和。
    if (avail > 0 && g_dcEma > 0) {
        if (millis() - g_ledAdjMs > LED_ADJ_MS) {
            g_ledAdjMs = millis();
            if (g_dcEma > RED_DC_SAT && g_ledAmp > LED_MIN) {
                // 饱和时快降电流，尽快把 ADC 拉回线性区、让被压平的脉动恢复
                g_ledAmp = (g_ledAmp > LED_STEP) ? (g_ledAmp - LED_STEP) : LED_MIN;
                particleSensor.setPulseAmplitudeRed(g_ledAmp);
                particleSensor.setPulseAmplitudeIR(g_ledAmp);
            } else if (g_dcEma < RED_DC_DIM && g_ledAmp < LED_MAX) {
                g_ledAmp = (g_ledAmp < LED_MAX - LED_STEP) ? (g_ledAmp + LED_STEP) : LED_MAX;
                particleSensor.setPulseAmplitudeRed(g_ledAmp);
                particleSensor.setPulseAmplitudeIR(g_ledAmp);
            }
        }
    }
    if (!g_finger) {            // 未佩戴 / 无有效脉动：显示 --
        heart_data = 0;
        spo2_data  = 0;
    }
    // ---- 调参诊断打印（每 500ms 一行；参数调稳后可删）----
    // 读数含义：
    //   red/ir  当前原始值；dc 直流基线 EMA；
    //   acR/acI 两通道窗口内 AC 的 max-min（易受单点毛刺影响，仅作参考）；
    //   rmsR/rmsI 两通道 AC 有效值 RMS —— 【主判据】实测空载 45~77 / 手指 122~511，门限 AC_RMS_MIN=100；
    //   PI_R/PI_I 两通道灌注指数(百分比) —— 会被 DC 带着跑，只作兜底，不能单独用来判活体；
    //   led 当前 LED 电流；cont 是否检测到遮挡；valid 是否判定有有效脉动（AC RMS + rpk 双判据）；
    //   beat 峰值滞回状态；gap 距上次有效信号多少 ms；
    //   rpk 自相关峰值的 EMA（0~1）—— 【辅助判据】门限 0.18（真脉搏实测 0.19~0.38）；
    //   rR  血氧 R 比值 =(AC_red/DC_red)/(AC_ir/DC_ir) —— 标定用，配合医用血氧仪取值即可拟合。
    static unsigned long lastDbgMs = 0;
    static int dbgRed = 0, dbgIr = 0;
    if (avail > 0) { dbgRed = lastRed; dbgIr = lastIr; }
    if (millis() - lastDbgMs >= 500) {
        lastDbgMs = millis();
        const int   acR  = windowAmp(history,   historyCount);
        const int   acI  = windowAmp(irHistory, irHistoryCount);
        const int   rmsR = (int)windowRms(history,   historyCount);
        const int   rmsI = (int)windowRms(irHistory, irHistoryCount);
        g_rmsI = (float)rmsI;
        const float piR = (g_dcEma > 0) ? (100.0f * (float)acR / (float)g_dcEma) : 0.0f;
        const float piI = (g_dcEma > 0) ? (100.0f * (float)acI / (float)g_dcEma) : 0.0f;
        // gap = 距离上一次“判定有效”过去了多少毫秒。信号断续时在 0~5000 之间来回跳；>5000 才会回 --。
        const unsigned long gapMs = (g_lastValidMs == 0) ? 999999UL : (millis() - g_lastValidMs);
        Serial.printf("[SPO2] ch=%s red=%d ir=%d dc=%d | acR=%d acI=%d | rmsR=%d rmsI=%d | PI_R=%.3f%% PI_I=%.3f%% | led=0x%02X | cont=%d valid=%d beat=%d gap=%lu | rpk=%.2f rR=%.3f | gate=0x%02X | acHr=%.0f | HR=%u SpO2=%u\n",
                      HR_USE_IR ? "IR" : "RED",
                      dbgRed, dbgIr, g_dcEma, acR, acI, rmsR, rmsI, piR, piI,
                      (unsigned)g_ledAmp, (int)g_fingerDc, (int)g_finger, (int)beat, gapMs,
                      g_acRpkEma, g_spo2R, g_gateMask, g_acHrEma,
                      (unsigned)heart_data, (unsigned)spo2_data);
        // ---- 自相关周期性诊断（每 500ms 一行）----
        // 读法：
        //   fs  实测采样率（Hz）。自相关折算心率必须用它，不能假想 25Hz。
        //   d   自相关峰所在的延迟（样本数）—— 真脉搏应落在一个稳定的 d 上。
        //   rel 峰显著度 = 自相关峰值 / 其它延迟的均值。
        //       真脉动（周期性）→ 峰显著 → rel 明显 >1（预期 3~20）；
        //       纯噪声（桌面 / 空气）→ 各延迟都趋于 0、只剩随机起伏 → rel 接近 1。
        //   hr  由峰位置折算的心率（bpm），可与上面 HR 字段对照是否一致。
        {
            const unsigned long nowFsMs = millis();
            if (acFsMs == 0) {
                acFsMs = nowFsMs;
            } else if (nowFsMs - acFsMs >= 1000) {
                acFs = (uint32_t)((unsigned long long)acSampleCnt * 1000ULL / (unsigned long)(nowFsMs - acFsMs));
                acSampleCnt = 0;
                acFsMs = nowFsMs;
            }
            int   dPk = -1, hrAc = 0;
            float rel = 0.0f, rmx = 0.0f;
            acAnalyze(&dPk, &rel, &hrAc, &rmx);
            // ★ 关键：把 rpk 接到判定链上（供 calculateHeartRate 的 rpkOk 门使用）★
            // 缓冲未满（开机前 ~10s）时 acAnalyze 直接 return，rmx=0 → 门控不通过 → 显示 --，符合预期。
            if (rmx > 0.0f) {
                g_acRpk   = rmx;
                g_acRpkMs = nowFsMs;
                // EMA 平滑：单帧 rpk 抖动大（实测同一场景 0.117↔0.163），直接判会让 valid 频繁抖动
                g_acRpkEma = (g_acRpkEma <= 0.0f)
                             ? rmx
                             : (g_acRpkEma * (1.0f - RPK_EMA_A) + rmx * RPK_EMA_A);
            }
            // ★2026-10-15b★ 权威心率：自相关周期（每 500ms 刷新），对漏检/重数心跳免疫 → 根治手背 140~150 翻倍虚高
            if (rmx >= RPK_MIN && hrAc >= 40 && hrAc <= 200) {
                g_acHrEma = (g_acHrEma <= 0.0f) ? (float)hrAc
                          : (g_acHrEma * (1.0f - AC_HR_EMA_A) + (float)hrAc * AC_HR_EMA_A);
            } else {
                g_acHrEma *= 0.85f;                 // 信号不足以给可靠周期 → 衰减，最终回 0（显示 --）
                if (g_acHrEma < 1.0f) g_acHrEma = 0.0f;
            }
            Serial.printf("[ACORR] fs=%u N=%d d=%d rpk=%.3f rel=%.2f hr=%d\n",
                          (unsigned)acFs, acFill, dPk, rmx, rel, hrAc);
        }
    }
}
void refresh_screen3_spo2()
{
    char buf[32];
    if (heart_data == 0 || spo2_data == 0) {
        lv_label_set_text(ui_Label26, "-- bpm");
        lv_label_set_text(ui_Label28, "-- %");
    } else {
        snprintf(buf, sizeof(buf), "%d bpm", heart_data);
        lv_label_set_text(ui_Label26, buf);
        snprintf(buf, sizeof(buf), "%d %%", spo2_data);
        lv_label_set_text(ui_Label28, buf);
    }
}
