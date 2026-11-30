<script setup>
import { computed } from 'vue'
import { useAiAnalysis } from '../composables/useAiAnalysis.js'
import { useAiSpeech } from '../composables/useAiSpeech.js'

const props = defineProps({
  kind: { type: String, required: true }, subjectId: { type: [String, Number], default: null },
  question: { type: String, default: '' }, label: { type: String, default: 'AI分析' },
  fallback: { type: Function, default: null }, disabled: { type: Boolean, default: false }, compact: { type: Boolean, default: false },
})
const { analyze, loading, activeContext } = useAiAnalysis()
const { speak } = useAiSpeech()
const busy = computed(() => loading.value && activeContext.value?.kind === props.kind && activeContext.value?.subjectId === props.subjectId)
async function run() {
  if (props.disabled || busy.value) return
  const result = await analyze({ kind: props.kind, subjectId: props.subjectId, question: props.question }, props.fallback || undefined)
  await speak(result?.summary || '')
}
</script>

<template>
  <button type="button" class="ai-action-button" :class="{ 'ai-action-button--compact': compact }" :disabled="disabled || busy" @click="run">
    <span class="ai-action-spark">✦</span><span>{{ busy ? '分析中…' : label }}</span>
  </button>
</template>

<style scoped>
.ai-action-button{display:inline-flex;align-items:center;gap:5px;min-height:30px;padding:5px 9px;border:1px solid #b8d6ff !important;border-radius:8px;background:linear-gradient(135deg,#eef6ff,#e7faff) !important;color:#2368c8 !important;font-size:11px;cursor:pointer;transition:.18s ease}.ai-action-button:hover:not(:disabled){border-color:#68a8ff !important;background:#e5f1ff !important;transform:translateY(-1px)}.ai-action-button:disabled{opacity:.55;cursor:not-allowed}.ai-action-button--compact{min-height:26px;padding:3px 7px;font-size:10px}.ai-action-spark{color:#1677ff;font-size:15px;line-height:1}
</style>
