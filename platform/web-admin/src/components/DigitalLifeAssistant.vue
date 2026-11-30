<script setup>
import { computed, onMounted, onUnmounted, ref, watch } from 'vue'
import { useRescue } from '../composables/useRescue.js'
import { useAiAnalysis } from '../composables/useAiAnalysis.js'
import { useAiSpeech } from '../composables/useAiSpeech.js'
import { useAiVoiceInput } from '../composables/useAiVoiceInput.js'
import AiResultPanel from './AiResultPanel.vue'
import penguinAsset from '../assets/juhang-penguin-rescue.png'
import penguinBlinkAsset from '../assets/juhang-penguin-rescue-blink.png'
import penguinListeningAsset from '../assets/juhang-penguin-rescue-listening.png'
import penguinThinkingAsset from '../assets/juhang-penguin-rescue-thinking.png'
import penguinSpeakingAsset from '../assets/juhang-penguin-rescue-speaking.png'

const { deviceRows, openEvents, sosEvents, missionContext, message, formatTimeShort, formatTime, eventTypeLabel, request, deviceDisplayId } = useRescue()
const { panelOpen: expanded, activeContext, result: analysisResult, loading: analysisLoading, error: analysisError, analyze, chat, resetConversation, setConversation, clearResult } = useAiAnalysis()
const { enabled: speechEnabled, speaking, error: speechError, toggle: toggleSpeech, speak: speakText, stop: stopSpeech } = useAiSpeech()
const { supported: voiceInputSupported, listening: voiceListening, transcript: voiceTranscript, interim: voiceInterim, error: voiceInputError, start: startVoiceInput, stop: stopVoiceInput } = useAiVoiceInput()

const busy = ref(false)
const draft = ref('')
const position = ref({ left: null, top: null })
const dragging = ref(false)
const dragMoved = ref(false)
const dragPoint = ref({ x: 0, y: 0 })
const dragOrigin = ref({ left: 0, top: 0 })
const historyOpen = ref(false)
const sessions = ref([])
const activeSessionId = ref('')
const serverConversationId = ref(null)
const isBlinking = ref(false)
const mouthOpen = ref(false)
let blinkTimer = null
let blinkStopTimer = null
let mouthTimer = null
const meetings = ref([])
const welcomeMessage = { role: 'assistant', text: '我是炬航助手。可以帮你快速判断设备状态、事件优先级和当前任务风险。', time: '' }
const messages = ref([{ ...welcomeMessage }])
const CHAT_STORAGE_KEY = 'juhang_ai_chat_history_v1'
const MAX_SESSIONS = 12
const MAX_MESSAGES_PER_SESSION = 80

const historyList = computed(() => [...sessions.value].sort((a, b) => new Date(b.updatedAt) - new Date(a.updatedAt)))
const currentSession = computed(() => sessions.value.find(item => item.id === activeSessionId.value) || null)

function newSessionId() {
  return `chat-${Date.now()}-${Math.random().toString(36).slice(2, 8)}`
}

function sessionTitle(items) {
  const firstQuestion = items.find(item => item.role === 'user')?.text?.trim()
  return firstQuestion ? firstQuestion.slice(0, 22) + (firstQuestion.length > 22 ? '…' : '') : '新对话'
}

function persistHistory() {
  const current = sessions.value.find(item => item.id === activeSessionId.value)
  if (!current) return
  current.messages = messages.value.slice(-MAX_MESSAGES_PER_SESSION).map(item => ({ role: item.role, text: String(item.text || ''), time: item.time || '' }))
  current.serverConversationId = serverConversationId.value
  current.title = sessionTitle(current.messages)
  current.updatedAt = new Date().toISOString()
  sessions.value = [...sessions.value].sort((a, b) => new Date(b.updatedAt) - new Date(a.updatedAt)).slice(0, MAX_SESSIONS)
  try { window.localStorage.setItem(CHAT_STORAGE_KEY, JSON.stringify(sessions.value)) } catch { /* 隐私模式或存储空间不足时仍可正常聊天 */ }
}

function createSession(saveCurrent = true) {
  if (saveCurrent) persistHistory()
  const session = { id: newSessionId(), serverConversationId: null, title: '新对话', createdAt: new Date().toISOString(), updatedAt: new Date().toISOString(), messages: [{ ...welcomeMessage }] }
  sessions.value = [session, ...sessions.value].slice(0, MAX_SESSIONS)
  activeSessionId.value = session.id
  messages.value = [{ ...welcomeMessage }]
  serverConversationId.value = null
  resetConversation()
  clearResult()
  historyOpen.value = false
  try { window.localStorage.setItem(CHAT_STORAGE_KEY, JSON.stringify(sessions.value)) } catch { /* ignore storage failures */ }
}

function loadHistory() {
  let saved = []
  try { saved = JSON.parse(window.localStorage.getItem(CHAT_STORAGE_KEY) || '[]') } catch { saved = [] }
  if (!Array.isArray(saved)) saved = []
  sessions.value = saved.filter(item => item && item.id && Array.isArray(item.messages)).map(item => ({
    id: String(item.id), title: String(item.title || sessionTitle(item.messages)), createdAt: item.createdAt || new Date().toISOString(),
    updatedAt: item.updatedAt || item.createdAt || new Date().toISOString(), serverConversationId: item.serverConversationId || null,
    messages: item.messages.slice(-MAX_MESSAGES_PER_SESSION).map(message => ({ role: message.role === 'user' ? 'user' : 'assistant', text: String(message.text || ''), time: message.time || '' }))
  })).slice(0, MAX_SESSIONS)
  const latest = historyList.value[0]
  if (latest) {
    activeSessionId.value = latest.id
    serverConversationId.value = latest.serverConversationId || null
    setConversation(serverConversationId.value)
    messages.value = latest.messages.length ? latest.messages : [{ ...welcomeMessage }]
  } else createSession(false)
}

function selectSession(session) {
  persistHistory()
  activeSessionId.value = session.id
  serverConversationId.value = session.serverConversationId || null
  setConversation(serverConversationId.value)
  messages.value = session.messages.length ? session.messages.map(item => ({ ...item })) : [{ ...welcomeMessage }]
  clearResult()
  historyOpen.value = false
}

function deleteSession(id) {
  sessions.value = sessions.value.filter(item => item.id !== id)
  if (activeSessionId.value === id) {
    const next = historyList.value[0]
    if (next) { activeSessionId.value = next.id; messages.value = next.messages.map(item => ({ ...item })) }
    else createSession(false)
  }
  try { window.localStorage.setItem(CHAT_STORAGE_KEY, JSON.stringify(sessions.value)) } catch { /* ignore storage failures */ }
}

function clearAllHistory() {
  sessions.value = []
  createSession(false)
  try { window.localStorage.removeItem(CHAT_STORAGE_KEY) } catch { /* ignore storage failures */ }
}

async function loadMeetings() {
  try { meetings.value = await request('/livekit/meeting/list') || [] }
  catch { meetings.value = [] }
}

const onlineCount = computed(() => deviceRows.value.filter(item => item.online && !item.stale).length)
const totalCount = computed(() => deviceRows.value.length)
const healthText = computed(() => {
  if (sosEvents.value.length) return '发现高优先级求救事件'
  if (openEvents.value.length) return `有 ${openEvents.value.length} 项事件待处置`
  if (totalCount.value && onlineCount.value < totalCount.value) return '部分设备暂未在线'
  return totalCount.value ? '设备链路运行正常' : '等待设备接入'
})
const stateTone = computed(() => sosEvents.value.length ? 'alert' : openEvents.value.length ? 'warn' : 'ok')
const latestEvent = computed(() => [...openEvents.value].sort((a, b) => new Date(b.occurredAt) - new Date(a.occurredAt))[0])
const missionText = computed(() => missionContext.value?.scenario || missionContext.value?.missionType || '暂无任务情景')
const voiceDraftPreview = computed(() => [voiceTranscript.value, voiceInterim.value].filter(Boolean).join(' ') || '正在听你说…')
const petAsset = computed(() => {
  if (voiceListening.value) return penguinListeningAsset
  if (busy.value || analysisLoading.value) return penguinThinkingAsset
  if (speaking.value) return mouthOpen.value ? penguinSpeakingAsset : penguinAsset
  return isBlinking.value ? penguinBlinkAsset : penguinAsset
})

watch([voiceTranscript, voiceInterim], () => {
  if (voiceListening.value) draft.value = voiceDraftPreview.value
})

watch(speaking, (active) => {
  if (mouthTimer) {
    window.clearInterval(mouthTimer)
    mouthTimer = null
  }
  mouthOpen.value = false
  if (!active) return
  mouthTimer = window.setInterval(() => {
    mouthOpen.value = !mouthOpen.value
  }, 180)
})

function localReply(question) {
  const q = question.toLowerCase().replace(/[？?！!，,。．.：:；;]/g, '')
  const turn = messages.value.filter(item => item.role === 'user').length
  if (/^(哈+|呵+|嘿+)$/.test(q)) return turn % 2 ? '哈哈，我在这儿。要不要试试问我“现在有没有告警”？' : '看来你是在测试我。没问题，我可以陪你看设备状态，也可以帮你梳理现场情况。'
  if (/^(好+|行+|可以|ok+|好的)$/.test(q)) return '好，我会继续盯着当前态势。有需要时直接问我设备、定位、网络或事件。'
  if (/^(嗯+|哦+|知道了|明白了)$/.test(q)) return '收到。当前信息我会保留在这次对话里，你可以继续追问。'
  if (q.includes('谢谢') || q.includes('感谢')) return '不用客气，救援现场优先保证安全；需要我查数据时直接说。'
  if (q.includes('你是谁') || q.includes('你叫什么') || q.includes('数字生命')) return '我是炬航助手，运行在指挥平台里的轻量数字生命，负责把设备、事件和任务信息整理成更容易执行的提示。'
  if (q.includes('听得懂') || q.includes('聪明') || q.includes('真的假的')) return '我能理解目前平台里的设备、告警、定位、网络和任务信息。遇到不确定的情况，我会明确告诉你，不会假装已经完成处置。'
  if (q.includes('设备') || q.includes('在线') || q.includes('状态')) {
    if (!totalCount.value) return '当前还没有收到设备上报。先确认头盔电源、手机热点和 MQTT 地址，再回到这里刷新状态。'
    if (q.includes('掉') || q.includes('断') || q.includes('离线') || q.includes('为什么')) return `${onlineCount.value}/${totalCount.value} 台设备稳定在线。若刚刚掉线，优先看头盔屏幕上的 Wi-Fi/MQTT 状态，再检查热点是否切换了频段。`
    const lines = [`当前共有 ${totalCount.value} 台设备，${onlineCount.value} 台稳定在线；${healthText.value}。`, `设备总数 ${totalCount.value} 台，在线 ${onlineCount.value} 台。${onlineCount.value < totalCount.value ? '还有设备需要复查连接。' : '当前链路保持正常。'}`, `我看到 ${onlineCount.value} 台设备在持续上报。${healthText.value}，建议继续观察最近一次上报时间。`]
    return lines[turn % lines.length]
  }
  if (q.includes('事件') || q.includes('告警') || q.includes('sos') || q.includes('求救')) {
    if (latestEvent.value) {
      if (q.includes('怎么') || q.includes('处理') || q.includes('建议')) return `${eventTypeLabel(latestEvent.value.type)}来自 ${deviceDisplayId(latestEvent.value.deviceId)}。建议先确认事件，再核对定位和现场影像，必要时通过通讯指挥下发简短指令。`
      return `目前有 ${openEvents.value.length} 项待处置事件，最新一项是 ${eventTypeLabel(latestEvent.value.type)}（${deviceDisplayId(latestEvent.value.deviceId)}）。要我继续帮你拆解处置顺序吗？`
    }
    return turn % 2 ? '暂时没有新的待处置事件，设备仍在正常监测。' : '当前事件列表是空的。可以保持地图和设备页打开，出现 SOS 或识别事件时我会优先提示。'
  }
  if (q.includes('网络') || q.includes('wifi') || q.includes('wi-fi') || q.includes('mqtt') || q.includes('连接') || q.includes('断线')) {
    return `当前数据链路${message.value.startsWith('已连接') ? '已接入指挥后台' : '仍在同步中'}。${q.includes('怎么') || q.includes('如何') ? '排查顺序建议是：热点 → IP/端口 → MQTT 登录信息 → 头盔重启。' : '如果设备离线，优先检查手机热点、MQTT 地址和头盔电源。'}`
  }
  if (q.includes('定位') || q.includes('位置') || q.includes('轨迹') || q.includes('gps')) return q.includes('没有') || q.includes('搜不到') ? 'GPS 搜不到时先移到开阔处，保持天线朝上并等待一到两分钟；定位成功后再看轨迹页的采样点。' : '定位页用于查看 GPS 状态、经纬度和轨迹摘要；救援大屏适合看整体位置关系，定位页适合核对细节。'
  if (q.includes('摄像') || q.includes('照片') || q.includes('影像') || q.includes('拍照')) return q.includes('失败') || q.includes('不行') ? '拍照失败通常先查 camera_01 是否在线、相机板是否供电，再看事件页是否收到快照回执。' : '现场影像页可以查看摄像头状态和快照；需要留证时先确认 camera_01 在线，再下达拍照。'
  if (q.includes('头灯') || q.includes('亮度') || q.includes('灯')) return q.includes('调') || q.includes('设置') ? '头盔设置页支持头灯模式和亮度调节。拖动亮度条后等一小段时间，屏幕会同步当前值。' : '建议夜间使用自动模式，必要时再手动提高亮度，避免持续高亮增加耗电。'
  if (q.includes('配网') || q.includes('热点') || q.includes('密码')) return q.includes('失败') || q.includes('卡') ? '配网卡住时先断开手机与头盔热点的移动数据切换，再回到配网页重新提交；成功后等设备自动回连。' : '配网建议优先使用手机热点：连接炬航头盔热点后填写 Wi-Fi 名称和密码，连接成功后再返回设备页确认在线。'
  if (q.includes('任务') || q.includes('现场')) return `当前任务情景：${missionText.value}。${q.includes('建议') || q.includes('怎么办') ? '先核对队员位置、通信链路和安全边界，再决定是否下发指令。' : '我可以继续根据设备状态和事件列表帮你做现场摘要。'}`
  if (q.includes('地图')) return '救援大屏适合观察全局态势：地图居中，设备、事件和围栏卡片浮在两侧；需要精确坐标时再进入定位页。'
  if (q.includes('你好') || q.includes('嗨') || q.includes('在吗')) return `在。我现在看到${totalCount.value ? ` ${totalCount.value} 台设备` : '暂无设备'}，可以直接问我设备、告警、定位、网络或任务。`
  if (q.includes('帮助') || q.includes('能做什么') || q.includes('怎么用')) return '我能做三件事：汇总设备状态、解释告警与定位信息、给出配网和现场操作提示。点击上方快捷按钮也可以快速查询。'
  if (q.includes('会议') || q.includes('开会')) {
    const list = meetings.value || []
    if (!list.length) return '当前没有会议记录。'
    if (/有.*会议|哪些|列出|全部|最近/.test(q)) {
      const items = list.slice(0, 5).map(m => {
        const time = m.startedAt ? formatTime(m.startedAt) : '时间未记录'
        const status = m.status === 1 ? '进行中' : '已结束'
        return `${m.topic || ('会议-' + m.roomId)}（房间 ${m.roomId}，${time}，${status}）`
      })
      return `最近会议：${items.join('；')}。${list.length > 5 ? '还有 ' + (list.length - 5) + ' 条更早记录。' : ''}`
    }
    const numMatch = q.match(/(\d+)/)
    if (numMatch) {
      const num = numMatch[1]
      const found = list.find(m => String(m.id).includes(num) || String(m.roomId).includes(num) || String(m.topic).includes(num))
      if (found) {
        const time = found.startedAt ? formatTime(found.startedAt) : '时间未记录'
        const end = found.endedAt ? formatTime(found.endedAt) : null
        const status = found.status === 1 ? '进行中' : '已结束'
        const participants = found.participants ? `参与人：${found.participants}` : `参与人数：${found.participantCount || 0}`
        return `会议 ${found.id}（${found.topic || ('会议-' + found.roomId)}，房间 ${found.roomId}）由 ${found.host || '未知'} 主持，于 ${time} 开始${end ? '，' + end + '结束' : ''}，当前状态：${status}，${participants}。`
      }
      return `未找到编号/房间为 ${num} 的会议记录。平台共有 ${list.length} 条会议历史。`
    }
    const latest = list[0]
    const time = latest.startedAt ? formatTime(latest.startedAt) : '时间未记录'
    const status = latest.status === 1 ? '进行中' : '已结束'
    return `最近一次会议是 ${latest.topic || ('会议-' + latest.roomId)}（房间 ${latest.roomId}），于 ${time} 开始，状态 ${status}。你可以直接问“会议123是什么时候开的”来查具体会议。`
  }
  const fallback = [
    `我先按当前态势给你一个判断：${healthText.value}。如果你想看得更细，可以告诉我设备、定位、网络、影像或任务。`,
    '我还没完全理解这句话。你可以换一种说法，或者直接问“设备在线吗”“有没有告警”“GPS 为什么没定位”。',
    '这件事我需要更多线索才能判断。你是在问操作方法，还是想让我分析当前设备数据？',
  ]
  return fallback[messages.value.filter(item => item.role === 'user').length % fallback.length]
}

async function ask(rawQuestion) {
  const question = String(rawQuestion || '').trim()
  if (!question || busy.value) return
  draft.value = ''
  messages.value.push({ role: 'user', text: question, time: formatTimeShort(new Date()) })
  persistHistory()
  busy.value = true
  let finalReply = ''
  try {
    const response = await chat(question, {
      view: 'assistant', deviceCount: totalCount.value, onlineCount: onlineCount.value,
      openEventCount: openEvents.value.length, missionType: missionContext.value?.missionType || null,
    }, null, serverConversationId.value)
    finalReply = response?.reply || ''
    if (response?.conversationId) serverConversationId.value = response.conversationId
  } catch {
    finalReply = localReply(question)
  }
  finalReply = finalReply || localReply(question)
  messages.value.push({ role: 'assistant', text: finalReply, time: formatTimeShort(new Date()) })
  persistHistory()
  busy.value = false
  // 文字回复先落地，语音在后台播放；云端 TTS 不应锁住输入框。
  void speakText(finalReply)
}

async function beginVoiceInput() {
  if (busy.value || voiceListening.value) return
  // A new question should be able to interrupt an answer that is still being
  // spoken. This only stops browser/cloud playback; it does not touch helmet audio.
  stopSpeech()
  draft.value = ''
  startVoiceInput()
}

function startVoiceHold(event) {
  event.currentTarget.setPointerCapture?.(event.pointerId)
  void beginVoiceInput()
}

async function endVoiceInput() {
  if (!voiceListening.value && !voiceTranscript.value) return
  const text = await stopVoiceInput()
  const question = String(text || voiceTranscript.value || '').trim()
  // Releasing the microphone only completes recognition. Keep the transcript
  // editable so a misheard word can be corrected before the user presses Send.
  if (question) draft.value = question
}

async function runAnalysis(kind, subjectId = null, question = '') {
  expanded.value = true
  const result = await analyze({ kind, subjectId, question, conversationId: serverConversationId.value }, (context) => ({
    kind: context.kind, subjectId: context.subjectId, generatedAt: new Date().toISOString(),
    riskLevel: stateTone.value === 'alert' ? 'HIGH' : stateTone.value === 'warn' ? 'MEDIUM' : 'LOW',
    summary: healthText.value,
    evidence: [{ label: '在线设备', value: `${onlineCount.value}/${totalCount.value || 0}` }, { label: '待处置事件', value: `${openEvents.value.length} 项` }],
    recommendations: [{ priority: openEvents.value.length ? 'P0' : 'P1', text: openEvents.value.length ? '先进入事件中心确认待处置事件。' : '继续观察设备上报和通信链路。', requiresConfirm: false }],
    disclaimer: '本地备用分析仅供指挥参考。', fallback: true,
  }))
  if (result?.conversationId) serverConversationId.value = result.conversationId
  persistHistory()
  await speakText(result?.summary || '')
}

function toggle() { expanded.value = !expanded.value }
function clearMessages() {
  messages.value = [{ role: 'assistant', text: '对话已清空。我会继续守护当前救援态势。', time: '' }]
  clearResult()
  persistHistory()
}

function safeLeftLimit() {
  const width = document.documentElement.clientWidth || window.innerWidth || 1280
  if (width <= 720) return 12
  if (width <= 1100) return 80
  // Keep the pet and expanded dialog outside the fixed navigation rail.
  return 240
}

const positionStyle = computed(() => {
  if (position.value.left == null) return {}
  const width = document.documentElement.clientWidth || window.innerWidth || 1280
  const height = document.documentElement.clientHeight || window.innerHeight || 720
  const minLeft = safeLeftLimit()
  const left = Math.max(minLeft, Math.min(width - 160, position.value.left))
  const top = Math.max(12, Math.min(height - 180, position.value.top ?? 12))
  return { left: `${left}px`, top: `${top}px`, right: 'auto', bottom: 'auto' }
})
function startDrag(event) {
  if (event.pointerType === 'mouse' && event.button !== 0) return
  const rect = event.currentTarget.closest('.digital-life')?.getBoundingClientRect()
  if (!rect) return
  const left = position.value.left == null ? Math.max(safeLeftLimit(), rect.left) : Math.max(safeLeftLimit(), position.value.left)
  const top = position.value.top == null ? rect.top : position.value.top
  position.value = { left, top }
  dragging.value = true
  dragMoved.value = false
  dragPoint.value = { x: event.clientX, y: event.clientY }
  dragOrigin.value = { left, top }
  event.currentTarget.setPointerCapture?.(event.pointerId)
}
function moveDrag(event) {
  if (!dragging.value) return
  const dx = event.clientX - dragPoint.value.x
  const dy = event.clientY - dragPoint.value.y
  if (Math.abs(dx) + Math.abs(dy) > 4) dragMoved.value = true
  const width = document.documentElement.clientWidth
  const height = document.documentElement.clientHeight
  const node = document.querySelector('.digital-life')
  const rect = node?.getBoundingClientRect()
  const maxLeft = Math.max(8, width - (rect?.width || 360) - 8)
  const maxTop = Math.max(8, height - (rect?.height || 70) - 8)
  position.value = { left: Math.min(maxLeft, Math.max(safeLeftLimit(), dragOrigin.value.left + dx)), top: Math.min(maxTop, Math.max(8, dragOrigin.value.top + dy)) }
}
function endDrag() { dragging.value = false }
function clickLauncher() { if (!dragMoved.value) toggle(); dragMoved.value = false }

function scheduleBlink() {
  blinkTimer = window.setTimeout(() => {
    isBlinking.value = true
    blinkStopTimer = window.setTimeout(() => { isBlinking.value = false }, 180)
    scheduleBlink()
  }, 4500 + Math.random() * 3500)
}

onMounted(() => {
  loadHistory()
  loadMeetings()
  // 提前缓存动作帧，第一次进入听/想/说状态时不会出现白帧或加载停顿。
  ;[penguinAsset, penguinBlinkAsset, penguinListeningAsset, penguinThinkingAsset, penguinSpeakingAsset].forEach((src) => {
    const image = new Image()
    image.src = src
  })
  scheduleBlink()
})
onUnmounted(() => {
  if (blinkTimer) window.clearTimeout(blinkTimer)
  if (blinkStopTimer) window.clearTimeout(blinkStopTimer)
  if (mouthTimer) window.clearInterval(mouthTimer)
})
</script>

<template>
  <section class="digital-life" :class="{ 'digital-life--open': expanded, 'digital-life--dragging': dragging }" :style="positionStyle" aria-label="炬航数字生命助手">
    <div v-if="expanded" class="digital-life-panel">
      <header class="digital-life-header" @pointerdown="startDrag" @pointermove="moveDrag" @pointerup="endDrag" @pointercancel="endDrag">
        <div class="digital-life-title">
          <div class="digital-life-avatar digital-life-avatar--small" :class="{ 'is-listening': voiceListening, 'is-thinking': busy || analysisLoading, 'is-speaking': speaking, 'is-alert': stateTone === 'alert' }" aria-hidden="true">
            <svg viewBox="0 0 48 48"><path d="M10 24a14 14 0 0 1 28 0v8a5 5 0 0 1-5 5H15a5 5 0 0 1-5-5v-8Z"/><path d="M14 23h20v8a4 4 0 0 1-4 4H18a4 4 0 0 1-4-4v-8Z"/><path d="M18 27h12M24 15v-3M19 15l-2-3M29 15l2-3"/></svg>
          </div>
          <div><strong>炬航助手</strong><small>救援态势数字生命 · 本地分析</small></div>
        </div>
        <button class="digital-life-icon-btn digital-life-speech-btn" :class="{ 'is-enabled': speechEnabled, 'is-speaking': speaking }" type="button" :aria-label="speechEnabled ? '关闭语音播报' : '开启语音播报'" :title="speechEnabled ? '关闭语音播报' : '开启语音播报'" @pointerdown.stop @click="toggleSpeech">{{ speaking ? '◖' : speechEnabled ? '♪' : '·' }}</button>
        <button class="digital-life-icon-btn" type="button" aria-label="停止播报" title="停止播报" @pointerdown.stop @click="stopSpeech">■</button>
        <button class="digital-life-icon-btn" type="button" aria-label="清空对话" title="清空对话" @pointerdown.stop @click="clearMessages">↺</button>
        <button class="digital-life-icon-btn" :class="{ 'is-active': historyOpen }" type="button" aria-label="查看对话记录" title="对话记录" @pointerdown.stop @click.stop="historyOpen = !historyOpen">▤</button>
        <button class="digital-life-icon-btn" type="button" aria-label="收起助手" title="收起助手" @pointerdown.stop @click="toggle">×</button>
      </header>
      <div v-if="historyOpen" class="digital-life-history" @pointerdown.stop>
        <div class="digital-life-history-head"><b>对话记录</b><button type="button" @click="createSession()">新对话</button></div>
        <div v-if="historyList.length" class="digital-life-history-list">
          <div v-for="item in historyList" :key="item.id" class="digital-life-history-item" :class="{ 'is-current': item.id === activeSessionId }">
            <button type="button" class="digital-life-history-select" @click="selectSession(item)">
              <b>{{ item.title }}</b><small>{{ item.messages.filter(message => message.role === 'user').length }} 条提问 · {{ formatTimeShort(new Date(item.updatedAt)) }}</small>
            </button>
            <button type="button" class="digital-life-history-delete" aria-label="删除这条记录" title="删除记录" @click="deleteSession(item.id)">×</button>
          </div>
        </div>
        <div v-else class="digital-life-history-empty">还没有保存的对话</div>
        <div class="digital-life-history-foot"><small>已同步服务器；离线时保存在本机</small><button type="button" @click="clearAllHistory">清空本机记录</button></div>
      </div>
      <div class="digital-life-status" :class="`digital-life-status--${stateTone}`">
        <span class="digital-life-status-dot"></span>
        <div><b>{{ healthText }}</b><small>{{ onlineCount }}/{{ totalCount || 0 }} 台设备稳定在线 · {{ message.startsWith('已连接') ? '数据链路正常' : '正在同步' }}</small></div>
      </div>
      <div class="digital-life-quick-actions">
        <button type="button" @click="runAnalysis('OVERVIEW')">AI态势摘要</button>
        <button type="button" @click="ask('设备是否在线？')">设备状态</button>
        <button type="button" @click="ask('现在有没有告警？')">分析告警</button>
        <button type="button" @click="ask('当前任务是什么？')">当前任务</button>
      </div>
      <div v-if="activeContext" class="digital-life-context"><span>当前分析</span><b>{{ activeContext.kind }}<small v-if="activeContext.subjectId"> · {{ activeContext.subjectId }}</small></b><button type="button" @click="clearResult">清除</button></div>
      <AiResultPanel :result="analysisResult" :loading="analysisLoading" :error="analysisError" :context="activeContext" />
      <div class="digital-life-messages" aria-live="polite">
        <div v-for="(item, index) in messages" :key="`${index}-${item.time}`" class="digital-life-message" :class="`digital-life-message--${item.role}`">
          <span>{{ item.text }}</span><small v-if="item.time">{{ item.time }}</small>
        </div>
        <div v-if="busy" class="digital-life-message digital-life-message--assistant digital-life-message--thinking"><span><i></i><i></i><i></i></span></div>
      </div>
      <form class="digital-life-input" @submit.prevent="ask(draft)">
        <input v-model="draft" maxlength="120" :disabled="busy || voiceListening" :placeholder="voiceListening ? voiceDraftPreview : '问问当前救援态势…'" aria-label="向炬航助手提问">
        <button class="digital-life-mic-btn" :class="{ 'is-listening': voiceListening }" type="button" :disabled="busy || !voiceInputSupported" :aria-label="voiceListening ? '松开结束语音输入' : '按住说话'" :title="voiceInputSupported ? (voiceListening ? '松开结束语音输入' : '按住说话') : '当前浏览器不支持语音识别'" @pointerdown.stop.prevent="startVoiceHold" @pointerup.stop.prevent="endVoiceInput" @pointercancel.stop.prevent="endVoiceInput" @pointerleave.stop.prevent="endVoiceInput">
          <svg viewBox="0 0 24 24" aria-hidden="true"><path d="M12 14.5a3.5 3.5 0 0 0 3.5-3.5V6a3.5 3.5 0 0 0-7 0v5a3.5 3.5 0 0 0 3.5 3.5Z"/><path d="M5 11a7 7 0 0 0 14 0M12 18v3M8.5 21h7"/></svg>
        </button>
        <button type="submit" :disabled="busy || voiceListening || !draft.trim()">发送</button>
      </form>
      <small class="digital-life-note" :class="{ 'has-error': speechError || voiceInputError || !voiceInputSupported }">{{ voiceInputError || (!voiceInputSupported ? '当前浏览器不支持语音识别，请改用文字输入。' : speechError ? '云端语音暂不可用，已尝试浏览器备用语音。' : voiceListening ? '松开麦克风后提交识别文字；不会自动监听。' : '按住麦克风说话，松开后交给炬航助手分析。') }} 建议仅供指挥参考。</small>
    </div>
    <button class="digital-life-pet" :class="{ 'is-listening': voiceListening, 'is-thinking': busy || analysisLoading, 'is-speaking': speaking }" type="button" :aria-label="expanded ? '收起炬航助手对话' : '打开炬航助手对话'" @pointerdown="startDrag" @pointermove="moveDrag" @pointerup="endDrag" @pointercancel="endDrag" @click="clickLauncher">
      <span class="digital-life-pet-status" :class="`is-${stateTone}`" aria-hidden="true"></span>
      <span v-if="voiceListening" class="digital-life-pet-wave" aria-hidden="true"><i></i><i></i><i></i></span>
      <span v-else-if="busy || analysisLoading" class="digital-life-pet-thinking" aria-hidden="true"><i></i><i></i><i></i></span>
      <span v-else-if="speaking" class="digital-life-pet-speaking" aria-hidden="true"><i></i><i></i></span>
      <img :src="petAsset" alt="炬航救援企鹅桌宠" draggable="false">
      <span class="digital-life-pet-tooltip">{{ expanded ? '点击收起对话' : speaking ? '正在播报' : busy || analysisLoading ? '正在分析' : '点击与我对话' }}</span>
    </button>
  </section>
</template>

<style scoped>
.digital-life{position:fixed;right:24px;bottom:24px;z-index:80;display:flex;flex-direction:column;align-items:flex-end;gap:4px;font-family:"MiSans","HarmonyOS Sans SC","Microsoft YaHei",sans-serif;color:#1d2c49;touch-action:none}.digital-life--dragging *{cursor:grabbing!important}.digital-life-launcher{position:relative;display:flex;align-items:center;gap:10px;min-height:64px;padding:9px 13px 9px 9px;border:1px solid rgba(255,255,255,.82);border-radius:20px;background:linear-gradient(135deg,rgba(255,255,255,.96),rgba(233,246,255,.92));box-shadow:0 15px 35px rgba(48,116,183,.2),inset 0 1px 0 #fff;cursor:grab;transition:transform .2s ease,box-shadow .2s ease}.digital-life-launcher:hover{transform:translateY(-3px);box-shadow:0 18px 42px rgba(48,116,183,.28),inset 0 1px 0 #fff}.digital-life-launcher:focus-visible,.digital-life-icon-btn:focus-visible,.digital-life-quick-actions button:focus-visible,.digital-life-input input:focus-visible,.digital-life-input button:focus-visible{outline:3px solid #6da7ff;outline-offset:2px}.digital-life-avatar{position:relative;display:grid;place-items:center;width:44px;height:44px;flex:none;border:1px solid #a8d8ff;border-radius:15px;background:linear-gradient(145deg,#1677ff,#54d9ff);box-shadow:0 7px 17px rgba(22,119,255,.25);overflow:hidden}.digital-life-avatar svg{width:33px;height:33px;fill:none;stroke:#fff;stroke-width:2.2;stroke-linecap:round;stroke-linejoin:round}.digital-life-avatar--small{width:34px;height:34px;border-radius:11px}.digital-life-avatar--small svg{width:25px;height:25px;stroke-width:2.4}.digital-life-launcher-copy{display:grid;gap:3px;text-align:left}.digital-life-launcher-copy b{font-size:13px;color:#245493}.digital-life-launcher-copy small{max-width:145px;overflow:hidden;text-overflow:ellipsis;white-space:nowrap;color:#7890aa;font-size:10px}.digital-life-launcher-arrow{margin-left:4px;color:#3478e6;font-size:20px}.digital-life-pulse{position:absolute;left:22px;top:22px;width:18px;height:18px;border:2px solid rgba(60,218,179,.7);border-radius:50%;animation:digital-life-pulse 2.2s ease-out infinite;pointer-events:none}.digital-life-pet{position:relative;width:116px;height:116px;padding:0;border:0;border-radius:50%;background:transparent;cursor:grab;filter:drop-shadow(0 12px 18px rgba(39,105,164,.25));transition:transform .2s ease,filter .2s ease}.digital-life-pet:hover{transform:translateY(-4px) scale(1.03);filter:drop-shadow(0 15px 22px rgba(39,105,164,.3))}.digital-life-pet img{display:block;width:100%;height:100%;object-fit:contain;user-select:none;pointer-events:none}.digital-life-pet-status{position:absolute;z-index:2;top:14px;right:14px;width:12px;height:12px;border:2px solid #fff;border-radius:50%;background:#2bbb8a;box-shadow:0 0 0 4px rgba(43,187,138,.16)}.digital-life-pet-status.is-warn{background:#edaa45;box-shadow:0 0 0 4px rgba(237,170,69,.16)}.digital-life-pet-status.is-alert{background:#e35b72;box-shadow:0 0 0 4px rgba(227,91,114,.17)}.digital-life-pet-tooltip{position:absolute;right:103px;bottom:26px;white-space:nowrap;padding:7px 10px;border:1px solid #d9e9f7;border-radius:999px;background:rgba(255,255,255,.94);box-shadow:0 8px 20px rgba(48,116,183,.14);color:#4774a4;font-size:11px;opacity:0;transform:translateX(4px);transition:opacity .18s ease,transform .18s ease;pointer-events:none}.digital-life-pet:hover .digital-life-pet-tooltip{opacity:1;transform:translateX(0)}.digital-life-pet:focus-visible{outline:3px solid #6da7ff;outline-offset:3px}.digital-life-pet:active{transform:scale(.98)}.digital-life-panel{width:min(370px,calc(100vw - 32px));padding:14px;border:1px solid rgba(255,255,255,.84);border-radius:22px;background:linear-gradient(145deg,rgba(255,255,255,.93),rgba(230,247,255,.9));box-shadow:0 22px 60px rgba(36,91,147,.24),inset 0 1px 0 #fff;backdrop-filter:blur(20px) saturate(140%)}.digital-life-header{display:flex;align-items:center;gap:5px;cursor:grab}.digital-life-title{display:flex;align-items:center;gap:9px;min-width:0;flex:1}.digital-life-title>div:last-child{display:grid;gap:2px;min-width:0}.digital-life-title strong{font-size:14px;color:#224c83}.digital-life-title small{font-size:10px;color:#7d91a8;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}.digital-life-icon-btn{width:34px;height:34px;border:0;border-radius:10px;background:rgba(226,239,253,.85);color:#5f78a1;font-size:18px;cursor:pointer}.digital-life-status{display:flex;align-items:center;gap:9px;margin-top:12px;padding:10px 11px;border:1px solid #d9e8f7;border-radius:14px;background:rgba(248,252,255,.76)}.digital-life-status-dot{width:9px;height:9px;border-radius:50%;background:#27b98a;box-shadow:0 0 0 5px rgba(39,185,138,.13);flex:none}.digital-life-status--warn .digital-life-status-dot{background:#edaa45;box-shadow:0 0 0 5px rgba(237,170,69,.14)}.digital-life-status--alert .digital-life-status-dot{background:#e45e72;box-shadow:0 0 0 5px rgba(228,94,114,.14)}.digital-life-status div{display:grid;gap:3px;min-width:0}.digital-life-status b{font-size:11px;color:#31537e}.digital-life-status small{color:#8998aa;font-size:10px;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}.digital-life-quick-actions{display:flex;gap:6px;margin-top:10px}.digital-life-quick-actions button{min-height:36px;flex:1;border:1px solid #cfe0f4;border-radius:10px;background:#f8fbff;color:#3d6da3;font-size:11px;cursor:pointer;transition:background .18s ease,border .18s ease}.digital-life-quick-actions button:hover{border-color:#9dc2fb;background:#edf5ff}.digital-life-messages{display:flex;flex-direction:column;gap:8px;max-height:230px;margin-top:10px;overflow:auto;padding:2px 2px 2px 0}.digital-life-message{display:flex;flex-direction:column;gap:3px;max-width:88%;font-size:12px;line-height:1.55}.digital-life-message span{padding:8px 10px;border-radius:12px}.digital-life-message small{padding:0 5px;color:#9aa8b9;font-size:9px}.digital-life-message--assistant{align-self:flex-start}.digital-life-message--assistant span{border:1px solid #dce9f6;background:#f8fbff;color:#3c5675;border-top-left-radius:4px}.digital-life-message--user{align-self:flex-end;align-items:flex-end}.digital-life-message--user span{background:#2d7ae5;color:#fff;border-top-right-radius:4px}.digital-life-message--thinking span{display:flex;gap:4px;align-items:center;padding:11px 13px}.digital-life-message--thinking i{width:5px;height:5px;border-radius:50%;background:#60a3ef;animation:digital-life-dot 1.1s infinite}.digital-life-message--thinking i:nth-child(2){animation-delay:.14s}.digital-life-message--thinking i:nth-child(3){animation-delay:.28s}.digital-life-input{display:grid;grid-template-columns:1fr auto auto;gap:7px;margin-top:10px}.digital-life-input input{min-width:0;height:40px;padding:0 11px;border:1px solid #d5e3f1;border-radius:10px;background:#fff;color:#29496d;font:12px inherit}.digital-life-input button{min-width:54px;border:0;border-radius:10px;background:#277be9;color:#fff;font-size:12px;cursor:pointer}.digital-life-input button:disabled{opacity:.45;cursor:not-allowed}.digital-life-mic-btn{display:grid;place-items:center;min-width:42px;width:42px;height:40px;padding:0;background:#eef6ff!important;color:#4d81be!important;touch-action:manipulation;user-select:none}.digital-life-mic-btn svg{width:19px;height:19px;fill:none;stroke:currentColor;stroke-width:1.8;stroke-linecap:round;stroke-linejoin:round}.digital-life-mic-btn.is-listening{background:#e4f8f1!important;color:#149b78!important;box-shadow:0 0 0 3px rgba(20,155,120,.14);animation:digital-life-mic-pulse 1.1s ease-in-out infinite}.digital-life-note{display:block;margin:9px 2px 0;color:#99a7b7;font-size:9px;line-height:1.4}@keyframes digital-life-pulse{0%{transform:scale(.65);opacity:.9}75%,100%{transform:scale(1.55);opacity:0}}@keyframes digital-life-dot{0%,70%,100%{opacity:.3;transform:translateY(0)}35%{opacity:1;transform:translateY(-3px)}}@keyframes digital-life-mic-pulse{50%{transform:scale(1.04)}}@media(max-width:720px){.digital-life{right:12px;bottom:12px}.digital-life-launcher{min-height:56px;border-radius:17px}.digital-life-launcher-copy small{max-width:110px}.digital-life-panel{width:calc(100vw - 24px)}.digital-life-pet{width:94px;height:94px}.digital-life-pet-tooltip{right:82px}}@media(prefers-reduced-motion:reduce){.digital-life-pulse,.digital-life-message--thinking i,.digital-life-mic-btn.is-listening{animation:none}.digital-life-launcher{transition:none}}
 .digital-life-context{display:flex;align-items:center;gap:6px;margin-top:9px;padding:7px 9px;border-radius:9px;background:#edf6ff;color:#7890aa;font-size:10px}.digital-life-context b{color:#3472c7;font-weight:600}.digital-life-context b small{font-weight:400}.digital-life-context button{margin-left:auto;border:0;background:transparent;color:#7b92ad;font-size:10px;cursor:pointer}.digital-life-speech-btn.is-enabled{background:#dff7ef;color:#198c73}.digital-life-speech-btn.is-speaking{animation:digital-life-speaking 1s ease-in-out infinite}.digital-life-avatar.is-speaking{box-shadow:0 0 0 5px rgba(35,190,153,.16),0 7px 18px rgba(22,119,255,.25)}.digital-life-avatar.is-thinking{animation:digital-life-thinking 1.1s ease-in-out infinite}.digital-life-avatar.is-alert{background:linear-gradient(145deg,#e35b72,#ffb15c);border-color:#ffc1b5}.digital-life-avatar.is-alert svg{stroke:#fff}.digital-life-launcher:has(.digital-life-avatar.is-alert){border-color:#ffc6c6}.digital-life-launcher:has(.digital-life-avatar.is-speaking){box-shadow:0 0 0 4px rgba(35,190,153,.12),0 18px 42px rgba(48,116,183,.28),inset 0 1px 0 #fff}@keyframes digital-life-speaking{50%{transform:scale(1.08)}}@keyframes digital-life-thinking{50%{transform:translateY(-2px) rotate(-2deg)}}
/* 桌宠靠右停放，避免压住仪表盘首列数据；展开后的对话框仍保持易读。 */
.digital-life{left:auto;right:20px;bottom:18px;align-items:flex-end}
.digital-life-pet{width:72px;height:72px}
.digital-life--open{display:block;width:min(440px,calc(100vw - 24px));}
.digital-life--open .digital-life-panel{width:min(370px,calc(100vw - 104px));margin-right:76px;position:relative}
.digital-life--open .digital-life-pet{position:absolute;right:-2px;bottom:8px;width:104px;height:104px;z-index:3}
.digital-life--open .digital-life-pet-tooltip{right:76px;left:auto;bottom:26px}
@media(min-width:1366px) and (min-height:820px){.digital-life{right:28px;bottom:22px}.digital-life-pet{width:80px;height:80px}.digital-life--open .digital-life-panel{margin-right:80px}.digital-life--open .digital-life-pet{width:110px;height:110px}}
@media(max-width:1100px){.digital-life{right:16px;left:auto;bottom:16px}.digital-life-pet{width:84px;height:84px}.digital-life--open{width:min(430px,calc(100vw - 16px))}.digital-life--open .digital-life-panel{width:min(370px,calc(100vw - 92px));margin-right:72px}.digital-life--open .digital-life-pet{width:96px;height:96px}}
@media(max-width:720px){.digital-life{left:12px;right:auto;bottom:12px}.digital-life-pet{width:112px;height:112px}.digital-life--open{width:calc(100vw - 20px)}.digital-life--open .digital-life-panel{width:100%;margin-left:0;padding-bottom:116px}.digital-life--open .digital-life-pet{left:8px;bottom:8px;width:100px;height:100px}.digital-life--open .digital-life-pet-tooltip{left:98px;bottom:26px}.digital-life--open .digital-life-input{position:relative;z-index:1}}
 .digital-life-pet img{transform-origin:50% 82%;will-change:transform}.digital-life-pet.is-listening img{animation:digital-life-pet-listen 1.1s ease-in-out infinite}.digital-life-pet.is-thinking img{animation:digital-life-pet-think 1.65s ease-in-out infinite}.digital-life-pet.is-speaking img{animation:digital-life-pet-speak .48s ease-in-out infinite}.digital-life-pet::before{content:"";position:absolute;inset:-9px;border:2px solid rgba(47,195,157,.5);border-radius:50%;opacity:0;pointer-events:none}.digital-life-pet.is-listening::before{opacity:1;animation:digital-life-listen-ring 1.25s ease-out infinite}.digital-life-pet.is-thinking::before{inset:-6px;border-color:rgba(91,144,237,.45);opacity:1;animation:digital-life-think-ring 1.8s ease-in-out infinite}.digital-life-pet-wave,.digital-life-pet-thinking,.digital-life-pet-speaking{position:absolute;z-index:4;display:flex;align-items:flex-end;gap:3px;padding:6px 8px;border:1px solid rgba(255,255,255,.9);border-radius:999px;background:rgba(236,252,247,.96);box-shadow:0 6px 15px rgba(43,142,123,.18);pointer-events:none}.digital-life-pet-wave{left:-4px;top:22px}.digital-life-pet-wave i{width:3px;height:9px;border-radius:99px;background:#1ca984;animation:digital-life-wave .85s ease-in-out infinite}.digital-life-pet-wave i:nth-child(2){height:15px;animation-delay:.12s}.digital-life-pet-wave i:nth-child(3){height:11px;animation-delay:.24s}.digital-life-pet-thinking{right:-3px;top:20px;background:rgba(241,247,255,.97);box-shadow:0 6px 15px rgba(67,112,184,.16)}.digital-life-pet-thinking i{width:5px;height:5px;border-radius:50%;background:#5a8ee5;animation:digital-life-thinking-dots 1s ease-in-out infinite}.digital-life-pet-thinking i:nth-child(2){animation-delay:.15s}.digital-life-pet-thinking i:nth-child(3){animation-delay:.3s}.digital-life-pet-speaking{right:-4px;top:24px;background:rgba(255,247,231,.97);box-shadow:0 6px 15px rgba(183,123,44,.16)}.digital-life-pet-speaking i{width:3px;height:8px;border-radius:99px;background:#e59a32;animation:digital-life-wave .55s ease-in-out infinite}.digital-life-pet-speaking i:nth-child(2){height:14px;animation-delay:.14s}.digital-life-avatar.is-listening{box-shadow:0 0 0 5px rgba(35,190,153,.16),0 7px 18px rgba(22,119,255,.25);animation:digital-life-listening-avatar 1s ease-in-out infinite}.digital-life-avatar.is-thinking{animation:digital-life-thinking 1.1s ease-in-out infinite}.digital-life-avatar.is-speaking{animation:digital-life-speaking 1s ease-in-out infinite}.digital-life-pet.is-listening .digital-life-pet-status{background:#1ca984;box-shadow:0 0 0 4px rgba(28,169,132,.18)}.digital-life-pet.is-thinking .digital-life-pet-status{background:#5a8ee5;box-shadow:0 0 0 4px rgba(90,142,229,.18)}.digital-life-pet.is-speaking .digital-life-pet-status{background:#e59a32;box-shadow:0 0 0 4px rgba(229,154,50,.18)}@keyframes digital-life-pet-listen{0%,100%{transform:translateY(0) rotate(-1deg)}50%{transform:translateY(-3px) rotate(1deg)}}@keyframes digital-life-pet-think{0%,100%{transform:translateY(0) rotate(0)}50%{transform:translateY(-6px) rotate(-2deg)}}@keyframes digital-life-pet-speak{0%,100%{transform:scale(1) translateY(0)}50%{transform:scale(1.025) translateY(-2px)}}@keyframes digital-life-listen-ring{0%{transform:scale(.78);opacity:.75}75%,100%{transform:scale(1.12);opacity:0}}@keyframes digital-life-think-ring{0%,100%{transform:scale(.96);opacity:.42}50%{transform:scale(1.05);opacity:.9}}@keyframes digital-life-wave{0%,100%{transform:scaleY(.65);opacity:.55}50%{transform:scaleY(1.1);opacity:1}}@keyframes digital-life-thinking-dots{0%,70%,100%{opacity:.3;transform:translateY(0)}35%{opacity:1;transform:translateY(-3px)}}@keyframes digital-life-listening-avatar{50%{transform:translateY(-2px)}}
 .digital-life-icon-btn.is-active{background:#dceeff;color:#2d74d8}.digital-life-history{margin-top:10px;padding:10px;border:1px solid #d7e7f6;border-radius:13px;background:rgba(248,252,255,.86)}.digital-life-history-head,.digital-life-history-foot{display:flex;align-items:center;gap:8px}.digital-life-history-head{justify-content:space-between;margin-bottom:7px;color:#315782;font-size:11px}.digital-life-history-head button,.digital-life-history-foot button{border:0;border-radius:8px;background:#e6f1ff;color:#3574c9;padding:5px 8px;font-size:10px;cursor:pointer}.digital-life-history-list{display:grid;gap:5px;max-height:150px;overflow:auto}.digital-life-history-item{display:flex;align-items:stretch;gap:4px;border:1px solid transparent;border-radius:9px}.digital-life-history-item.is-current{border-color:#a9cdf6;background:#eef6ff}.digital-life-history-select{display:grid;gap:3px;min-width:0;flex:1;padding:7px 8px;border:0;background:transparent;text-align:left;color:#3c5c80;cursor:pointer}.digital-life-history-select b{overflow:hidden;text-overflow:ellipsis;white-space:nowrap;font-size:11px;font-weight:600}.digital-life-history-select small{color:#94a4b7;font-size:9px}.digital-life-history-delete{width:25px;border:0;background:transparent;color:#9aaabd;font-size:16px;cursor:pointer}.digital-life-history-delete:hover{color:#df6879}.digital-life-history-empty{padding:12px 4px;color:#94a4b7;text-align:center;font-size:10px}.digital-life-history-foot{justify-content:space-between;margin-top:8px}.digital-life-history-foot small{color:#9aa8b8;font-size:9px}
</style>
