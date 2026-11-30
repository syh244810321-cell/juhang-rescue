#pragma once
// ======================== 2026-10-15c：任务栈水位取证（纯诊断，不影响任何功能行为） ========================
// 【目的】给"砍任务栈"提供实测依据。任务栈一旦创建就永不归还，是内部 DRAM 最大的固定开销
//        （本工程常驻合计 ~60KB），但凭感觉砍有栈溢出风险 —— 必须先量出每个任务的真实峰值用量。
//
// 【为什么是"登记制"】本 SDK 预编译库里 uxTaskGetSystemState() / vTaskList() 都【没有符号】
//        （头文件有声明，链接报 undefined reference），无法枚举全部任务；
//        只有 uxTaskGetStackHighWaterMark(TaskHandle_t) 可用。
//        ⇒ 各任务创建后主动把句柄登记进来，主循环再逐个查水位。
//
// 【用法】在 xTaskCreatePinnedToCore(...) 之后加一行：
//        memDiagRegister("任务名", 句柄变量, 该任务声明的栈字节数);
//
// 【读法】串口每 MEM_DIAG_TASK_MS 打一行：
//        remain   = 该任务自启动以来的【历史最低剩余栈】（字节）← 这是安全余量
//        declared = 源码里声明的栈大小
//        peak     = declared - remain = 峰值实际用量
//        判据：若 remain 长期很大（如声明 16384 却剩 12000），说明峰值只用 ~4384，可放心砍到 8192。
//        ⚠️ 必须看 remain 的【长期最小值】，不要只看一次读数；建议留 ≥25% 余量再砍。
//
// 【限制】⚠️ 只登记【常驻任务】。临时任务（如 asr_up）删除后句柄失效，
//        再调 uxTaskGetStackHighWaterMark 属未定义行为，严禁登记。
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

// 登记一个常驻任务。name 建议与 xTaskCreate 的第 2 参数一致，便于日志对照。
void memDiagRegister(const char* name, TaskHandle_t handle, unsigned declaredStackBytes);
