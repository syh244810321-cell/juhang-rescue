import { ref } from 'vue'
import { getSessionToken } from './useAuth.js'

const apiBase = import.meta.env.VITE_API_BASE || `${window.location.origin}/api`
const panelOpen = ref(false)
const activeContext = ref(null)
const result = ref(null)
const loading = ref(false)
const error = ref('')
const history = ref([])
const conversationId = ref(null)

// 与 useRescue.js 同一套演示开关：环境变量 + URL 参数双条件。
const demoMode = import.meta.env.VITE_DEMO_DATA === 'true'
  && new URLSearchParams(window.location.search).get('demo') === '1'

// 演示模式的 AI 记录：演示站没有 AI 后端，直接给内存数据，
// 避免打不通 8080 时刷 500 并在控制台报错。
const demoMinutesAgo = (m) => new Date(Date.now() - m * 60 * 1000).toISOString()
const demoConversations = [
  {
    id: 'demo-ai-1', view: 'EVENT', title: 'SOS 求救事件 · 处置建议',
    createdAt: demoMinutesAgo(48), updatedAt: demoMinutesAgo(45),
    messages: [
      { id: 'demo-ai-1-m1', role: 'user', createdAt: demoMinutesAgo(48), content: 'helmet_01 触发 SOS 求救，最后定位在北侧林道，请给出处置建议。' },
      {
        id: 'demo-ai-1-m2', role: 'analysis', createdAt: demoMinutesAgo(47), fallback: true,
        content: '结合最近上报时间、电量与任务区域判断：该点位位于既定搜索区内，建议优先派最近小队核实。',
        analysis: {
          riskLevel: 'HIGH',
          evidence: [{ label: '上报时间', value: '2 分钟前' }, { label: '电量', value: '78%' }, { label: '任务区域', value: '雁荡山核心搜救区' }],
          recommendations: [
            { priority: 'P1', text: '立即调度距该点位最近的小队前往核实', requiresConfirm: true },
            { priority: 'P2', text: '保持与求救设备的心率/血氧持续回传', requiresConfirm: false },
          ],
        },
      },
      { id: 'demo-ai-1-m3', role: 'assistant', createdAt: demoMinutesAgo(45), content: '已生成调度建议：优先确认求救点位，避开落石区，保持视频回传。' },
    ],
  },
  {
    id: 'demo-ai-2', view: 'DEVICE', title: 'helmet_02 设备诊断',
    createdAt: demoMinutesAgo(96), updatedAt: demoMinutesAgo(92),
    messages: [
      { id: 'demo-ai-2-m1', role: 'user', createdAt: demoMinutesAgo(96), content: 'helmet_02 数据滞后且摄像头自检 FAIL，可能是什么问题？' },
      {
        id: 'demo-ai-2-m2', role: 'analysis', createdAt: demoMinutesAgo(92), fallback: true,
        content: '设备最近上报时间距今超过 90 分钟，且摄像头模块自检失败，建议先确认供电与排线。',
        analysis: {
          riskLevel: 'NORMAL',
          evidence: [{ label: '上报间隔', value: '92 分钟' }, { label: '摄像头自检', value: 'FAIL' }, { label: '电量', value: '42%' }],
          recommendations: [
            { priority: 'P1', text: '检查摄像头排线与供电，必要时重启设备', requiresConfirm: false },
            { priority: 'P2', text: '若持续离线，转入人工巡检任务', requiresConfirm: true },
          ],
        },
      },
    ],
  },
  {
    id: 'demo-ai-3', view: 'assistant', title: '数字生命对话 · 任务简报',
    createdAt: demoMinutesAgo(150), updatedAt: demoMinutesAgo(146),
    messages: [
      { id: 'demo-ai-3-m1', role: 'user', createdAt: demoMinutesAgo(150), content: '帮我起一段北侧林道失联人员搜寻的任务简报。' },
      { id: 'demo-ai-3-m2', role: 'assistant', createdAt: demoMinutesAgo(146), content: '任务目标：搜寻北侧林道失联人员；搜索范围：既定任务区域；现场约束：优先确认 SOS 点位、避开落石区、保持视频回传。' },
    ],
  },
]

function authHeaders() {
  const headers = { 'content-type': 'application/json' }
  const token = getSessionToken()
  if (token) headers.Authorization = `Bearer ${token}`
  return headers
}

async function request(path, body, timeoutMs = 12000, method = 'POST') {
  // 演示模式不请求真实 AI 服务：analyze/chat 的调用方会走本地备用结果，
  // 记录列表/详情由 demoConversations 提供。
  if (demoMode) throw new Error('演示模式不请求真实 AI 服务')
  const controller = new AbortController()
  const timeout = window.setTimeout(() => controller.abort(), timeoutMs)
  try {
    const response = await fetch(`${apiBase}${path}`, {
      method, headers: authHeaders(), ...(body === undefined ? {} : { body: JSON.stringify(body) }), signal: controller.signal,
    })
    let payload = null
    try { payload = await response.json() } catch { payload = null }
    if (!response.ok) throw new Error(payload?.message || payload?.error || `AI服务暂不可用（${response.status}）`)
    return payload
  } catch (cause) {
    if (cause?.name === 'AbortError') throw new Error('AI服务响应超时，已切换本地备用回复')
    throw cause
  } finally {
    window.clearTimeout(timeout)
  }
}

function fallbackResult(context = {}) {
  const labels = {
    OVERVIEW: ['当前态势摘要', '首页数据已汇总，建议优先关注待处置事件和离线设备。'],
    SITUATION: ['大屏态势分析', '地图、设备和事件信息已集中展示，建议先核对高优先级告警。'],
    EVENT: ['事件处置建议', '建议先确认事件真实性，再核对定位、设备状态和现场影像。'],
    DEVICE: ['设备诊断', '建议查看最近上报时间、Wi-Fi/MQTT 状态和 GPS 状态。'],
    PHOTO: ['现场影像分析', '当前无法连接视觉模型，请由指挥员人工核对照片。'],
    MISSION: ['任务简报建议', '建议明确任务目标、搜索范围和现场安全约束。'],
    GUIDANCE: ['指挥话术建议', '请先确认对象和行动区域，再发送简短、可执行的指令。'],
    TRACK: ['轨迹解释', '建议结合最近上报时间、GPS 状态和任务区域判断轨迹是否异常.'],
  }
  const [title, summary] = labels[context.kind] || ['现场分析', '建议结合当前设备和事件信息进行人工确认。']
  return {
    kind: context.kind || 'CHAT', subjectId: context.subjectId || null,
    generatedAt: new Date().toISOString(), summary, riskLevel: 'UNKNOWN',
    evidence: [{ label: '分析模式', value: '本地备用分析' }],
    recommendations: [{ priority: 'P1', text: title + '：' + summary, requiresConfirm: false }],
    disclaimer: '云端模型暂不可用，以上内容仅供指挥参考。', fallback: true,
  }
}

async function analyze(context, fallback = fallbackResult) {
  activeContext.value = { ...context }
  panelOpen.value = true
  loading.value = true
  error.value = ''
  result.value = null
  try {
    result.value = await request('/ai/analyze', {
      kind: context.kind, subjectId: context.subjectId || null, question: context.question || '', conversationId: context.conversationId || conversationId.value,
    }, 30000)
    if (result.value?.conversationId) conversationId.value = result.value.conversationId
  } catch (cause) {
    error.value = cause.message || 'AI分析失败'
    result.value = typeof fallback === 'function' ? fallback(context, cause) : fallback
  } finally {
    loading.value = false
    if (result.value) history.value.unshift(result.value)
  }
  return result.value
}

async function chat(question, context = {}, fallback = null, requestedConversationId = conversationId.value) {
  try {
    const response = await request('/ai/chat', { question, context, conversationId: requestedConversationId || null })
    if (response?.conversationId) conversationId.value = response.conversationId
    return response || { reply: '' }
  } catch (cause) {
    if (fallback) return fallback(cause)
    throw cause
  }
}

async function listConversations() {
  if (demoMode) {
    return demoConversations.map(c => ({
      id: c.id, title: c.title, view: c.view,
      messageCount: c.messages.length, createdAt: c.createdAt, updatedAt: c.updatedAt,
    }))
  }
  const response = await request('/ai/conversations', undefined, 12000, 'GET')
  return response?.items || []
}

async function getConversation(id) {
  if (demoMode) {
    const found = demoConversations.find(c => c.id === id)
    if (!found) throw new Error('该记录不在演示数据中')
    return found
  }
  return request(`/ai/conversations/${encodeURIComponent(id)}`, undefined, 12000, 'GET')
}

async function deleteConversation(id) {
  if (demoMode) throw new Error('演示模式不可删除记录；请在真实模式下操作')
  return request(`/ai/conversations/${encodeURIComponent(id)}`, undefined, 12000, 'DELETE')
}

function resetConversation() { conversationId.value = null }
function setConversation(id) { conversationId.value = id || null }

function openChat(context = {}) {
  activeContext.value = { ...context }
  panelOpen.value = true
}
function closePanel() { panelOpen.value = false }
function clearResult() { result.value = null; error.value = ''; activeContext.value = null }

export function useAiAnalysis() {
  return { panelOpen, activeContext, result, loading, error, history, conversationId, analyze, chat, listConversations, getConversation, deleteConversation, resetConversation, setConversation, openChat, closePanel, clearResult, fallbackResult }
}
