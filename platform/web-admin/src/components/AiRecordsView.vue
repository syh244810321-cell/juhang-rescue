<script setup>
import { computed, onMounted, ref } from 'vue'
import { useAiAnalysis } from '../composables/useAiAnalysis.js'

const { listConversations, getConversation, deleteConversation } = useAiAnalysis()
const items = ref([])
const selectedId = ref(null)
const detail = ref(null)
const loading = ref(false)
const error = ref('')
const detailLoading = ref(false)

const selected = computed(() => items.value.find(item => item.id === selectedId.value) || null)
const typeLabel = (item) => ({ assistant: '数字生命对话', OVERVIEW: '态势摘要', SITUATION: '大屏分析', EVENT: '事件分析', DEVICE: '设备诊断', PHOTO: '影像分析', MISSION: '任务分析', GUIDANCE: '指挥话术', TRACK: '轨迹解释' }[item?.view] || 'AI记录')
const roleLabel = (message) => ({ user: '你', assistant: '炬航助手', analysis: '结构化分析' }[message?.role] || '系统')
const timeLabel = (value) => value ? new Date(value).toLocaleString('zh-CN', { month: '2-digit', day: '2-digit', hour: '2-digit', minute: '2-digit' }) : '—'

async function refresh() {
  loading.value = true; error.value = ''
  try {
    const remoteItems = await listConversations()
    items.value = remoteItems
    if (!selectedId.value && items.value.length) selectedId.value = items.value[0].id
    if (selectedId.value && items.value.some(item => item.id === selectedId.value)) await open(selectedId.value)
    else detail.value = null
  } catch (cause) { error.value = cause.message || 'AI记录加载失败' }
  finally { loading.value = false }
}

async function open(id) {
  selectedId.value = id; detailLoading.value = true; error.value = ''
  try { detail.value = await getConversation(id) } catch (cause) { error.value = cause.message || '记录详情加载失败' }
  finally { detailLoading.value = false }
}

async function remove(item) {
  if (!window.confirm(`确定删除“${item.title}”及其分析记录吗？`)) return
  try { await deleteConversation(item.id); if (selectedId.value === item.id) { selectedId.value = null; detail.value = null }; await refresh() }
  catch (cause) { error.value = cause.message || '删除失败' }
}

onMounted(refresh)
</script>

<template>
  <section class="view ai-records-view">
    <header class="topbar ai-records-topbar">
      <div><h2>AI记录</h2><small>数字生命对话、结构化分析与处置建议</small></div>
      <div class="topbar-actions"><span v-if="loading" class="ai-records-sync">同步中…</span><button class="btn-primary" type="button" @click="refresh">刷新记录</button></div>
    </header>
    <div class="ai-records-layout">
      <aside class="ai-record-list panel">
        <div class="ai-record-list-head"><div><b>最近记录</b><small>仅显示当前登录账号</small></div><span>{{ items.length }}</span></div>
        <p v-if="error" class="ai-record-error">{{ error }}</p>
        <button v-for="item in items" :key="item.id" type="button" class="ai-record-item" :class="{ active: item.id === selectedId }" @click="open(item.id)">
          <span class="ai-record-item-icon">✦</span><span class="ai-record-item-main"><b>{{ item.title }}</b><small>{{ typeLabel(item) }} · {{ item.messageCount || 0 }} 条 · {{ timeLabel(item.updatedAt) }}</small></span><span class="ai-record-item-arrow">›</span>
          <i class="ai-record-delete" role="button" tabindex="0" title="删除记录" @click.stop="remove(item)" @keydown.enter.stop="remove(item)">×</i>
        </button>
        <div v-if="!loading && !items.length" class="ai-record-empty"><span>✦</span><b>还没有AI记录</b><small>打开右下角炬航助手，或在事件、设备、任务页面点击 AI 分析。</small></div>
      </aside>
      <main class="ai-record-detail panel">
        <template v-if="detail">
          <div class="ai-detail-head"><div><span class="ai-detail-kicker">{{ typeLabel(detail) }}</span><h3>{{ detail.title }}</h3><small>更新时间 {{ timeLabel(detail.updatedAt) }}</small></div><button class="btn-ghost" type="button" @click="refresh">重新加载</button></div>
          <div v-if="detailLoading" class="ai-detail-loading">正在读取记录…</div>
          <div v-else class="ai-detail-messages">
            <article v-for="message in detail.messages" :key="message.id" class="ai-detail-message" :class="`role-${message.role}`">
              <div class="ai-detail-message-meta"><b>{{ roleLabel(message) }}</b><small>{{ timeLabel(message.createdAt) }}</small><span v-if="message.fallback" class="ai-fallback-tag">备用分析</span></div>
              <p>{{ message.content }}</p>
              <div v-if="message.analysis" class="ai-detail-analysis">
                <div class="ai-analysis-risk">风险 {{ message.analysis.riskLevel || 'UNKNOWN' }}</div>
                <div v-if="message.analysis.evidence?.length" class="ai-analysis-evidence"><span v-for="entry in message.analysis.evidence" :key="entry.label"><b>{{ entry.label }}</b>{{ entry.value }}</span></div>
                <ul v-if="message.analysis.recommendations?.length"><li v-for="entry in message.analysis.recommendations" :key="entry.text"><strong>{{ entry.priority }}</strong>{{ entry.text }}<em v-if="entry.requiresConfirm">需人工确认</em></li></ul>
              </div>
            </article>
          </div>
        </template>
        <div v-else class="ai-record-detail-empty"><span>✦</span><h3>选择一条AI记录</h3><p>这里会集中展示对话原文、分析依据、风险等级和处理建议。</p></div>
      </main>
    </div>
    <p class="ai-records-note">记录保存的是脱敏文本和结构化结果，不保存 Wi‑Fi 密码、设备令牌或精确坐标；云端不可用时会标记为备用分析。</p>
  </section>
</template>

<style scoped>
.ai-records-view{background:linear-gradient(180deg,#f5faff,#edf5fc);color:#24456a}.ai-records-topbar{background:rgba(255,255,255,.78);border-bottom:1px solid #dceafa}.ai-records-topbar h2{color:#245a9b;font-size:20px}.ai-records-topbar small{color:#7a96b5}.ai-records-sync{font-size:12px;color:#6d90b4}.ai-records-layout{display:grid;grid-template-columns:minmax(290px,360px) minmax(0,1fr);gap:16px;padding:18px;flex:1;min-height:0}.ai-records-view .panel{background:rgba(255,255,255,.8);border:1px solid #d7e7f7;border-left:1px solid #d7e7f7;border-radius:18px;box-shadow:0 12px 30px rgba(77,132,186,.09)}.ai-record-list{display:flex;flex-direction:column;min-height:0;overflow:auto;padding:14px}.ai-record-list-head{display:flex;justify-content:space-between;align-items:center;padding:2px 3px 12px;border-bottom:1px solid #e4eef8}.ai-record-list-head div{display:grid;gap:3px}.ai-record-list-head b{font-size:15px;color:#294e79}.ai-record-list-head small{font-size:11px;color:#8ba2bb}.ai-record-list-head>span{min-width:30px;padding:5px 8px;text-align:center;border-radius:12px;background:#e9f3ff;color:#3980da;font-size:12px}.ai-record-item{display:flex;align-items:center;gap:9px;width:100%;margin-top:8px;padding:10px;border:1px solid transparent;border-radius:12px;background:transparent;color:#315478;text-align:left;cursor:pointer}.ai-record-item:hover{background:#f2f8ff;border-color:#cfe2f7}.ai-record-item.active{background:linear-gradient(135deg,#e8f3ff,#f7fbff);border-color:#9fc8f7;box-shadow:0 5px 14px rgba(53,125,220,.1)}.ai-record-item-icon{display:grid;place-items:center;width:28px;height:28px;border-radius:9px;background:#e8f3ff;color:#4388e4;flex:none}.ai-record-item-main{display:grid;gap:3px;min-width:0;flex:1}.ai-record-item-main b{overflow:hidden;text-overflow:ellipsis;white-space:nowrap;font-size:12px}.ai-record-item-main small{overflow:hidden;text-overflow:ellipsis;white-space:nowrap;color:#8ba2bb;font-size:10px}.ai-record-item-arrow{color:#98b5d2;font-size:21px}.ai-record-delete{font-style:normal;color:#a8bdd0;font-size:16px;padding:3px 4px;cursor:pointer}.ai-record-delete:hover{color:#df6271}.ai-record-empty,.ai-record-detail-empty{display:grid;place-items:center;text-align:center;gap:8px;padding:44px 24px;color:#89a2bb}.ai-record-empty span,.ai-record-detail-empty span{display:grid;place-items:center;width:44px;height:44px;border-radius:14px;background:#edf6ff;color:#5595e5;font-size:22px}.ai-record-empty b,.ai-record-detail-empty h3{margin:0;color:#56799c;font-size:14px}.ai-record-empty small,.ai-record-detail-empty p{max-width:230px;margin:0;line-height:1.6;font-size:11px}.ai-record-error{margin:10px 2px 0;color:#c95b6a;font-size:11px}.ai-record-detail{display:flex;flex-direction:column;min-height:0;padding:18px}.ai-detail-head{display:flex;justify-content:space-between;align-items:flex-start;gap:12px;padding-bottom:14px;border-bottom:1px solid #e2edf7}.ai-detail-kicker{color:#4388e4;font-size:10px;letter-spacing:.08em}.ai-detail-head h3{margin:4px 0 3px;color:#294e79;font-size:19px}.ai-detail-head small{color:#8ca3bb;font-size:11px}.btn-ghost{padding:7px 10px;border:1px solid #c8dff5;border-radius:9px;background:#f6fbff;color:#3e7ec6;font-size:11px;cursor:pointer}.ai-detail-messages{overflow:auto;padding:14px 4px 4px;display:flex;flex-direction:column;gap:12px}.ai-detail-message{padding:11px 13px;border:1px solid #e0ecf7;border-radius:13px;background:#fff;max-width:88%}.ai-detail-message.role-user{align-self:flex-end;background:#eaf4ff;border-color:#c9e1fa}.ai-detail-message.role-analysis{max-width:100%;background:#f8fbff;border-left:4px solid #65a4ee}.ai-detail-message-meta{display:flex;align-items:center;gap:8px;margin-bottom:5px}.ai-detail-message-meta b{color:#396a9d;font-size:11px}.ai-detail-message-meta small{color:#9aafc3;font-size:10px}.ai-fallback-tag{padding:2px 6px;border-radius:8px;background:#fff1d9;color:#ae7b2c;font-size:9px}.ai-detail-message p{margin:0;color:#365573;font-size:13px;line-height:1.65;white-space:pre-wrap}.ai-detail-analysis{margin-top:10px;padding:10px;border-radius:10px;background:#f1f7ff}.ai-analysis-risk{display:inline-block;padding:3px 8px;border-radius:8px;background:#e2efff;color:#3375c4;font-size:10px}.ai-analysis-evidence{display:flex;flex-wrap:wrap;gap:6px;margin-top:8px}.ai-analysis-evidence span{display:grid;gap:2px;padding:5px 7px;border-radius:7px;background:#fff;color:#597694;font-size:10px}.ai-analysis-evidence b{color:#2f5f91}.ai-detail-analysis ul{display:grid;gap:6px;padding:0;margin:9px 0 0;list-style:none}.ai-detail-analysis li{display:flex;align-items:baseline;gap:7px;color:#57738e;font-size:11px;line-height:1.5}.ai-detail-analysis li strong{color:#3680db}.ai-detail-analysis li em{margin-left:auto;color:#c27c34;font-style:normal;font-size:9px}.ai-detail-loading{padding:28px;color:#7593b2;text-align:center;font-size:12px}.ai-records-note{margin:0;padding:0 20px 14px;color:#8ca3ba;font-size:10px}@media(max-width:820px){.ai-records-layout{grid-template-columns:1fr;padding:12px}.ai-record-list{max-height:320px}.ai-record-detail{min-height:420px}.ai-records-note{padding:0 14px 12px}}
</style>
