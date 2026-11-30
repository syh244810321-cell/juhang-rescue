<script setup>
defineProps({ result: { type: Object, default: null }, loading: Boolean, error: { type: String, default: '' }, context: { type: Object, default: null } })
</script>

<template>
  <section class="ai-result-panel" aria-live="polite">
    <div v-if="loading" class="ai-result-loading"><i></i><i></i><i></i><span>正在整理现场数据…</span></div>
    <div v-else-if="result" class="ai-result-body">
      <header><span class="ai-result-kind">{{ context?.kind || result.kind || 'AI分析' }}<em v-if="result.fallback">备用</em></span><small>{{ result.generatedAt ? new Date(result.generatedAt).toLocaleString('zh-CN', { hour12: false }) : '' }}</small></header>
      <div class="ai-result-summary"><b>结论</b><p>{{ result.summary }}</p></div>
      <div v-if="result.evidence?.length" class="ai-result-evidence"><b>依据</b><div v-for="item in result.evidence" :key="`${item.label}-${item.value}`"><span>{{ item.label }}</span><strong>{{ item.value }}</strong></div></div>
      <div v-if="result.recommendations?.length" class="ai-result-recommendations"><b>建议</b><div v-for="item in result.recommendations" :key="`${item.priority}-${item.text}`"><em>{{ item.priority || '建议' }}</em><span>{{ item.text }}</span><small v-if="item.requiresConfirm">需人工确认</small></div></div>
      <small class="ai-result-disclaimer">{{ result.disclaimer || 'AI建议仅供指挥参考，最终处置以现场指挥为准。' }}</small>
    </div>
    <p v-else-if="error" class="ai-result-error">{{ error }}</p>
    <p v-else class="ai-result-empty">从页面上的 AI 按钮开始分析，结果会显示在这里。</p>
  </section>
</template>

<style scoped>
.ai-result-panel{margin-top:10px;border:1px solid #d6e6f6;border-radius:13px;background:rgba(255,255,255,.7);overflow:hidden}.ai-result-loading{display:flex;align-items:center;gap:5px;padding:14px;color:#6f87a1;font-size:11px}.ai-result-loading i{width:6px;height:6px;border-radius:50%;background:#4f9df3;animation:ai-dot 1s infinite}.ai-result-loading i:nth-child(2){animation-delay:.15s}.ai-result-loading i:nth-child(3){animation-delay:.3s}.ai-result-body{padding:11px}.ai-result-body header{display:flex;justify-content:space-between;align-items:center;margin-bottom:8px}.ai-result-kind{padding:3px 7px;border-radius:999px;background:#e8f2ff;color:#3076d6;font-size:10px}.ai-result-kind em{margin-left:4px;padding:1px 4px;border-radius:4px;background:#fff0e3;color:#b86828;font-size:8px;font-style:normal}.ai-result-body header small{color:#9aaabd;font-size:9px}.ai-result-summary b,.ai-result-evidence>b,.ai-result-recommendations>b{display:block;color:#385779;font-size:11px}.ai-result-summary p{margin:5px 0 9px;color:#3a526f;font-size:12px;line-height:1.55}.ai-result-evidence,.ai-result-recommendations{display:grid;gap:5px;margin-top:8px}.ai-result-evidence>div{display:flex;justify-content:space-between;gap:8px;padding:5px 7px;border-radius:7px;background:#f5f9fe;font-size:10px}.ai-result-evidence span{color:#8495aa}.ai-result-evidence strong{color:#486281;font-weight:600;text-align:right}.ai-result-recommendations>div{display:grid;grid-template-columns:auto 1fr auto;gap:6px;align-items:start;font-size:11px;line-height:1.45}.ai-result-recommendations em{padding:1px 5px;border-radius:4px;background:#fff0e3;color:#b86828;font-style:normal;font-size:9px}.ai-result-recommendations span{color:#405a78}.ai-result-recommendations small{color:#d17a45;font-size:9px;white-space:nowrap}.ai-result-disclaimer{display:block;margin-top:10px;color:#98a7b8;font-size:9px;line-height:1.4}.ai-result-error,.ai-result-empty{padding:14px;margin:0;color:#7d8fa5;font-size:11px}.ai-result-error{color:#c46873}@keyframes ai-dot{50%{opacity:.3;transform:translateY(-2px)}}
</style>
