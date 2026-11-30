#ifndef PSRAM_ALLOC_H
#define PSRAM_ALLOC_H
// ============================================================================
//  大缓冲统一分配助手（2026-10-14 新增）
// ----------------------------------------------------------------------------
//  背景：内部 DRAM 只有约 320KB，实测开机 setup 走完后只剩 84KB free，
//        而语音上传(百度 ASR) / 救援遥测 HTTPS 都要 ~70KB 才敢做 TLS 握手，
//        属于「擦线通过」⇒ 任何额外分配都会把语音和遥测一起打掉。
//  这些静态大数组（预滚缓冲、地图路线点、心率自相关窗…）生命周期全程、访问频率低，
//        放进 PSRAM 对实时性无影响，却能一次性腾出 ~30KB 内部 DRAM。
//
//  用法：把 `static T buf[N];` 改成 `static T* buf = NULL;`，
//        在对应模块的 *_init() 里调用 `buf = (T*)psram_alloc(sizeof(T)*N);`
//        **调用方必须判 NULL**（PSRAM 分配失败时会回落内部 RAM，双失败才为 NULL）。
// ============================================================================
#include <stddef.h>
#include <stdlib.h>
#include "esp_heap_caps.h"

// 优先 PSRAM；失败回落内部 RAM；再失败返回 NULL
static inline void* psram_alloc(size_t n) {
    if (n == 0) return NULL;
    void* p = heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!p) p = heap_caps_malloc(n, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!p) p = malloc(n);
    return p;
}

#endif // PSRAM_ALLOC_H
