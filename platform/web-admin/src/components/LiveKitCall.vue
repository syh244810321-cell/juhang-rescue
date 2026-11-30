<script setup>
import { computed, onMounted, onUnmounted, ref, watch } from 'vue'
import { useLiveKitCall } from '../composables/useLiveKitCall.js'
import { getSessionToken, useAuth } from '../composables/useAuth.js'
import micOnIcon from '../assets/icons/livekit/mic-on.png'
import micOffIcon from '../assets/icons/livekit/mic-off.png'
import cameraOnIcon from '../assets/icons/livekit/camera-on.png'
import cameraOffIcon from '../assets/icons/livekit/camera-off.png'

const props = defineProps({
  mode: { type: String, default: 'full' }, // 'full' = 栏目内整屏视图；'pip' = 右下角小窗
})
const emit = defineEmits(['close', 'open'])

// 被 App 端以 web-view / iframe 嵌入时（房间 URL 带 clientType=app），退出 / 结束会议改由 App 原生按钮接管。
// 此处隐藏网页内的「退出 / 结束会议」按钮，避免点击后 SPA 在 web-view 内部跳回网页后台界面。
const isEmbeddedApp = typeof window !== 'undefined' && new URLSearchParams(window.location.search).get('clientType') === 'app'

const { active, connected, stateText, error, participants, participantCount, muted, cameraOff, roomId, meta, callTypeLabel, isHost, apiBase: callApiBase, toggleMic, toggleCamera, setLocalEl, setRemoteEl, setRemoteContainer, setPipMode, leaveCall, closeMeeting, inviteUsers, clearActive } = useLiveKitCall()
const root = ref(null)
const localVideo = ref(null)
const remoteGrid = ref(null)
let dragCleanup = null

// 会议中邀请人员
const showInviteDialog = ref(false)
const inviteAccounts = ref([])
const inviteLoading = ref(false)
const inviteSending = ref(false)
const inviteError = ref('')
const selectedInvitees = ref([])
const { username: currentUser } = useAuth()
const inMeetingNames = computed(() => {
  const set = new Set()
  participants.value.forEach(p => set.add(p.name || p.identity))
  return set
})
const meName = computed(() => (currentUser.value || '').trim().toLowerCase())
const availableInvitees = computed(() => inviteAccounts.value.filter(acc => {
  if (!acc.online) return false
  if (inMeetingNames.value.has(acc.username)) return false
  if (meName.value && (acc.username || '').trim().toLowerCase() === meName.value) return false
  return true
}))

function openInviteDialog() {
  showInviteDialog.value = true
  selectedInvitees.value = []
  loadInviteAccounts()
}
async function loadInviteAccounts() {
  inviteLoading.value = true
  inviteError.value = ''
  try {
    const token = getSessionToken()
    const endpoint = callApiBase.value || `${window.location.origin}/api`
    const res = await fetch(`${endpoint}/auth/accounts`, {
      headers: { Authorization: `Bearer ${token}` }
    })
    if (!res.ok) throw new Error('获取在线人员失败')
    const data = await res.json()
    inviteAccounts.value = Array.isArray(data) ? data.map(item => typeof item === 'string' ? { username: item, online: false } : { username: item.username, online: Boolean(item.online) }) : []
  } catch (e) {
    inviteError.value = e?.message || '加载失败'
  } finally {
    inviteLoading.value = false
  }
}
async function sendInvites() {
  if (!selectedInvitees.value.length) return
  inviteSending.value = true
  inviteError.value = ''
  try {
    await inviteUsers([...selectedInvitees.value])
    showInviteDialog.value = false
    selectedInvitees.value = []
  } catch (e) {
    inviteError.value = e?.message || '邀请失败'
  } finally {
    inviteSending.value = false
  }
}

const state = computed(() => stateText.value)
const participantName = computed(() => meta.value.participantName)
const clientType = computed(() => meta.value.clientType)
const maxParticipants = computed(() => meta.value.maxParticipants)
const isPip = computed(() => props.mode === 'pip')
// 本机预览是否独占中央（无远端参与者时）
const solo = computed(() => !participants.value.length)
// 按实际参会人数显式决定 grid 列数，避免 auto-fit 在某些宽度下空出中间列
const gridClass = computed(() => {
  const n = participantCount.value
  if (n <= 1) return 'grid-solo'
  if (n === 2) return 'grid-duo'
  if (n <= 4) return 'grid-trio'
  return 'grid-many'
})

async function leave() {
  await leaveCall()
  if (isEmbeddedApp) return // 嵌入 App：由 App 原生「退出会议」按钮关闭 web-view，不在此跳回网页后台
  emit('close')
}
async function endMeeting() {
  await closeMeeting()
  if (isEmbeddedApp) return
  emit('close')
}
function open() { emit('open') }

function startDrag(e) {
  if (!root.value || props.mode !== 'pip') return
  if (e.button !== 0 || e.target.closest('button')) return
  e.preventDefault()
  const rect = root.value.getBoundingClientRect()
  const offsetX = e.clientX - rect.left
  const offsetY = e.clientY - rect.top
  const onMove = (ev) => {
    const vw = window.innerWidth
    const vh = window.innerHeight
    let x = ev.clientX - offsetX
    let y = ev.clientY - offsetY
    x = Math.max(0, Math.min(x, vw - rect.width))
    y = Math.max(0, Math.min(y, vh - rect.height))
    root.value.style.left = `${x}px`
    root.value.style.top = `${y}px`
    root.value.style.right = 'auto'
    root.value.style.bottom = 'auto'
  }
  const onUp = () => {
    document.removeEventListener('mousemove', onMove)
    document.removeEventListener('mouseup', onUp)
  }
  document.addEventListener('mousemove', onMove)
  document.addEventListener('mouseup', onUp)
}

onMounted(() => {
  setPipMode(props.mode === 'pip')
  setLocalEl(localVideo.value)
  setRemoteEl(remoteGrid.value)
  if (props.mode === 'pip' && root.value) {
    const head = root.value.querySelector('.livekit-head')
    if (head) {
      head.addEventListener('mousedown', startDrag)
      dragCleanup = () => head.removeEventListener('mousedown', startDrag)
    }
  }
})

watch(() => props.mode, (mode) => { setPipMode(mode === 'pip') })

onUnmounted(() => {
  // 注意：切换 full/pip 时另一个实例会立即重新 setLocalEl/setRemoteEl，
  // 这里不要清成 null，否则挂载顺序不同会导致画面丢失。
  if (dragCleanup) { dragCleanup(); dragCleanup = null }
  // 兜底清掉「单会议锁」：无论网页端直接关标签/刷新，还是 App 退出会议（走原生 navigateBack 不触发 leaveCall），
  // 组件卸载时都清一次 sessionStorage 里的 rescue-lk-active，避免 2 分钟 TTL 内残留导致误报「另一个标签页在会议中」。
  clearActive()
})
</script>

<template>
  <div ref="root" :class="['livekit-call', isPip ? 'pip' : 'full']">
    <header class="livekit-head">
      <div>
        <span class="livekit-kicker">LIVEKIT ROOM</span>
        <h2>实时音视频会议</h2>
        <div class="livekit-meta">
          <span>{{ callTypeLabel }}</span>
          <span>房间：{{ roomId }}</span>
          <span>参会 {{ participantCount }}/{{ maxParticipants }}</span>
        </div>
      </div>
      <div class="livekit-head-actions">
        <button v-if="isPip" type="button" class="livekit-open" @click="open">展开</button>
        <button v-if="!isEmbeddedApp" class="livekit-close" type="button" @click="leave">退出</button>
      </div>
    </header>

    <div class="livekit-layout">
      <section ref="remoteGrid" :class="['livekit-remote-grid', gridClass]">
        <!-- 本机预览直接放在会议画面区：无他人时独占中央，有他人时作为其中一个方格 -->
        <div ref="localVideo" :class="['livekit-self-preview', { solo }]"><span>本机预览</span></div>
        <!-- 远端参与者卡片：有视频时显示视频，关闭摄像头时保留占位框 -->
        <div v-for="person in participants" :key="person.identity" class="lk-remote-card" :class="{ 'no-video': !person.hasVideo }">
          <div class="lk-remote-video" :ref="el => setRemoteContainer(person.identity, el)"></div>
          <div class="lk-remote-placeholder">
            <span class="lk-remote-avatar">{{ (person.name || '?').slice(0, 1) }}</span>
            <b>{{ person.name }}<span v-if="person.isHost" class="host-badge">主持人</span></b>
            <small>摄像头已关闭</small>
          </div>
          <span class="lk-remote-name">{{ person.name }}<span v-if="person.isHost" class="host-badge">主持人</span></span>
        </div>
        <p v-if="solo" class="livekit-self-hint">{{ state }}<small>等待网页或 App 端加入同一房间</small></p>
      </section>
      <aside class="livekit-roster">
        <div class="roster-title">
          <b>会议成员</b>
          <div class="roster-title-right">
            <button v-if="!isPip" type="button" class="roster-invite-btn" @click="openInviteDialog" :disabled="!connected" title="邀请人员">+</button>
            <span>{{ participantCount }}/{{ maxParticipants }}</span>
          </div>
        </div>
        <div class="roster-row local"><span class="avatar">我</span><div><b>{{ participantName }}<span v-if="isHost" class="host-badge">主持人</span></b><small>本机 · {{ clientType === 'app' ? 'App' : '网页' }}</small></div><i :class="{ off: muted }">{{ muted ? '麦克风关' : '麦克风开' }}</i><i :class="{ off: cameraOff }">{{ cameraOff ? '摄像头关' : '摄像头开' }}</i></div>
        <div v-for="person in participants" :key="person.identity" class="roster-row"><span class="avatar">{{ (person.name || '?').slice(0, 1) }}</span><div><b>{{ person.name }}<span v-if="person.isHost" class="host-badge">主持人</span></b><small>已加入</small></div><i :class="{ off: !person.audio }">{{ person.audio ? '麦克风开' : '麦克风关' }}</i><i :class="{ off: !person.video }">{{ person.video ? '摄像头开' : '摄像头关' }}</i></div>
      </aside>
    </div>

    <p v-if="error" class="livekit-error">{{ error }}</p>

    <!-- 会议中邀请人员弹窗 -->
    <div v-if="showInviteDialog" class="lk-invite-dialog" @click.self="showInviteDialog = false">
      <div class="lk-invite-panel">
        <header class="lk-invite-head">
          <h4>邀请人员</h4>
          <button type="button" class="lk-invite-close" @click="showInviteDialog = false">×</button>
        </header>
        <div class="lk-invite-body">
          <p v-if="inviteLoading" class="lk-invite-status">加载中…</p>
          <p v-else-if="inviteError" class="lk-invite-error">{{ inviteError }}</p>
          <p v-else-if="!availableInvitees.length" class="lk-invite-status">暂无其他在线人员</p>
          <label v-for="acc in availableInvitees" :key="acc.username" class="lk-invite-row">
            <input type="checkbox" :value="acc.username" v-model="selectedInvitees" />
            <span class="lk-invite-dot" :class="{ on: acc.online }"></span>
            <span class="lk-invite-name">{{ acc.username }}</span>
          </label>
        </div>
        <footer class="lk-invite-foot">
          <button type="button" :disabled="!selectedInvitees.length || inviteSending" @click="sendInvites">
            {{ inviteSending ? '邀请中…' : `邀请 (${selectedInvitees.length})` }}
          </button>
        </footer>
      </div>
    </div>

    <div class="livekit-controls">
      <button type="button" :disabled="!connected" @click="toggleMic" :class="{ off: muted }">
        <img :src="muted ? micOffIcon : micOnIcon" class="lk-ctrl-icon" alt="" />
        <span>{{ muted ? '打开麦克风' : '关闭麦克风' }}</span>
      </button>
      <button type="button" :disabled="!connected" @click="toggleCamera" :class="{ off: cameraOff }">
        <img :src="cameraOff ? cameraOffIcon : cameraOnIcon" class="lk-ctrl-icon" alt="" />
        <span>{{ cameraOff ? '打开摄像头' : '关闭摄像头' }}</span>
      </button>
      <button v-if="isHost && !isEmbeddedApp" type="button" class="livekit-hangup" @click="endMeeting">结束会议</button>
    </div>
  </div>
</template>

<style scoped>
/* full：栏目内整屏视图，不再遮挡其它界面 */
.livekit-call{position:relative;display:flex;flex-direction:column;width:100%;height:100%;padding:18px;border:1px solid #2b5871;border-radius:14px;background:#071522;color:#e8f0f7;box-sizing:border-box;overflow:hidden}
/* pip：右下角常驻小窗，不挡主界面 */
.livekit-call.pip{position:fixed;right:16px;bottom:16px;z-index:200;width:340px;max-width:calc(100vw - 32px);height:auto;max-height:calc(100vh - 32px);border-radius:12px;box-shadow:0 18px 50px #000a;padding:12px}
.livekit-head{display:flex;justify-content:space-between;align-items:flex-start;gap:10px}
.livekit-call.pip .livekit-head{cursor:move;user-select:none}
.livekit-kicker{color:#57d9ff;font:700 13px ui-monospace,monospace;letter-spacing:.16em}
.livekit-head h2{margin:6px 0 8px;color:#fff;font-size:22px}
.livekit-meta{display:flex;gap:8px;flex-wrap:wrap}
.livekit-meta span{padding:4px 8px;border:1px solid #28516b;border-radius:99px;color:#d8eef8;font-weight:600;font-size:14px}
.livekit-head-actions{display:flex;gap:8px;flex-shrink:0}
.livekit-close{border:1px solid #30576c;border-radius:7px;background:transparent;color:#dcecf6;padding:8px 12px;cursor:pointer;font-weight:600}
.livekit-open{border:1px solid #2f73e8;border-radius:7px;background:#2f73e8;color:#fff;padding:8px 12px;cursor:pointer;font-weight:700}
.livekit-layout{display:grid;grid-template-columns:minmax(0,1fr) 220px;gap:12px;flex:1;min-height:0;margin:14px 0}
.livekit-call.pip .livekit-layout{grid-template-columns:minmax(0,1fr);gap:8px;margin:10px 0}
.livekit-remote-grid{position:relative;display:grid;grid-template-columns:repeat(auto-fit,minmax(230px,1fr));grid-auto-rows:minmax(0,1fr);gap:8px;align-content:center;min-width:0;min-height:0;overflow:hidden;padding:10px;border:1px solid #1c4057;border-radius:12px;background:#0b1d2b}
.livekit-remote-grid.grid-solo{grid-template-columns:minmax(0,1fr)}
.livekit-remote-grid.grid-duo{grid-template-columns:repeat(2,minmax(0,1fr))}
.livekit-remote-grid.grid-trio{grid-template-columns:repeat(2,minmax(0,1fr))}
.livekit-remote-grid.grid-many{grid-template-columns:repeat(3,minmax(0,1fr))}
.livekit-call.pip .livekit-remote-grid{max-height:200px;overflow:auto;padding:6px}
.livekit-remote-grid :deep(video),.lk-attached-video{width:100%;height:100%;object-fit:cover;display:block}
.livekit-remote-grid :deep(.livekit-self-preview video){object-fit:cover}
/* 远端参与者卡片：始终保留格子，摄像头关闭时显示占位 */
.lk-remote-card{position:relative;overflow:hidden;border:2px solid #2f6f8c;border-radius:9px;background:#122b3b;min-height:200px;display:flex;align-items:center;justify-content:center}
.lk-remote-card.no-video{border-color:#3a5668;background:#0d1f2b}
.lk-remote-video{position:absolute;inset:0;width:100%;height:100%}
.lk-remote-placeholder{position:absolute;inset:0;display:none;flex-direction:column;align-items:center;justify-content:center;gap:8px;color:#cfe6f1;z-index:2}
.lk-remote-card.no-video .lk-remote-placeholder{display:flex}
.lk-remote-avatar{display:grid;place-items:center;width:56px;height:56px;border-radius:50%;background:#1a5570;color:#fff;font-size:24px;font-weight:700}
.lk-remote-placeholder b{font-size:17px;color:#e6f2f7;font-weight:700}
.lk-remote-placeholder small{font-size:14px;color:#aecbdb;font-weight:600}
.lk-remote-name{position:absolute;left:6px;bottom:5px;padding:3px 8px;border-radius:4px;background:#0008;color:#fff;font-size:13px;z-index:3}
/* 主持人标签：名字旁的小徽标，用于区分会议创建人 */
.host-badge{display:inline-block;margin-left:6px;padding:1px 7px;border-radius:10px;background:#f0a830;color:#1a1205;font-size:11px;font-weight:700;line-height:1.5;vertical-align:middle;letter-spacing:.5px}
.lk-remote-placeholder .host-badge{margin-left:8px}
/* 本机预览：作为会议画面区的一个方格，无他人时独占中央 */
.livekit-self-preview{position:relative;overflow:hidden;border:2px solid #53d5f4;border-radius:9px;background:#122b3b;min-height:200px;display:flex;align-items:center;justify-content:center}
.livekit-self-preview.solo{grid-column:1/-1;min-height:min(56vh,440px)}
.livekit-self-preview :deep(video),.livekit-self-preview.lk-attached-video{width:100%;height:100%;object-fit:cover;display:block}
.livekit-self-preview span{position:absolute;left:6px;bottom:5px;padding:3px 8px;border-radius:4px;background:#0008;color:#fff;font-size:13px;z-index:2}
.livekit-self-hint{position:absolute;left:0;right:0;bottom:18px;text-align:center;color:#dcecf6;font-size:17px;font-weight:600;pointer-events:none;z-index:1}
.livekit-self-hint small{display:block;color:#abc7d7;font-size:14px;margin-top:4px}
.livekit-call.pip .livekit-self-preview,.livekit-call.pip .livekit-self-preview.solo{grid-column:1/-1;min-height:0;height:168px}
.livekit-call.pip .livekit-self-hint{display:none}
.livekit-call.pip .lk-remote-card{display:none}
.livekit-roster{overflow:auto;padding:12px;border:1px solid #1c4057;border-radius:12px;background:#0b1d2b}
.livekit-call.pip .livekit-roster{display:none}
.roster-title{display:flex;justify-content:space-between;align-items:center;margin-bottom:10px;color:#fff}
.roster-title-right{display:flex;align-items:center;gap:8px}
.roster-title span{color:#7dddf7;font-size:15px}
.roster-invite-btn{display:grid;place-items:center;width:26px;height:26px;border:1px solid #2f73e8;border-radius:50%;background:#2f73e8;color:#fff;font-size:20px;line-height:1;cursor:pointer;padding:0}
.roster-invite-btn:disabled{opacity:.5;cursor:not-allowed}
.roster-row{display:grid;grid-template-columns:28px 1fr;gap:8px;align-items:center;padding:9px 0;border-top:1px solid #17384c}
.roster-row>div{min-width:0}
.roster-row b,.roster-row small{display:block;overflow:hidden;text-overflow:ellipsis;white-space:nowrap}
.roster-row b{color:#e6f2f7;font-size:15px;font-weight:700}
.roster-row small{margin-top:2px;color:#aecbdb;font-size:13px;font-weight:600}
.avatar{display:grid;place-items:center;width:32px;height:32px;border-radius:50%;background:#1a5570;color:#fff;font-size:15px;font-weight:700}
.roster-row i{display:none}
.roster-row.local,.roster-row{position:relative}
.livekit-error{margin:0 0 12px;color:#ffb0b8;font-size:14px}
.livekit-controls{display:flex;gap:10px;flex-wrap:wrap}
.livekit-controls button{flex:1;min-width:96px;border:1px solid #2f6f8c;border-radius:8px;background:#11314a;color:#e8f0f7;padding:11px 12px;cursor:pointer;font-size:16px;line-height:1;display:inline-flex;align-items:center;justify-content:center;gap:8px}
.livekit-controls button:disabled{opacity:.5;cursor:not-allowed}
.livekit-controls button.off{border-color:#8a4a52;background:#2a1518;color:#ffb8c0}
.livekit-controls button.off .lk-ctrl-icon{filter:brightness(0) invert(0.9)}
.livekit-controls .livekit-hangup{flex:0 0 auto;border-color:#a5464f;background:#3a1c20;color:#ffc2c8}
.livekit-controls .livekit-hangup:hover{background:#4d242a}
.lk-ctrl-icon{width:22px;height:22px;display:block;flex-shrink:0}
/* 会议中邀请人员弹窗 */
.lk-invite-dialog{position:fixed;inset:0;z-index:300;display:grid;place-items:center;background:#000a}
.lk-invite-panel{width:min(320px, calc(100vw - 40px));max-height:min(420px, calc(100vh - 80px));display:flex;flex-direction:column;border:1px solid #1c4057;border-radius:12px;background:#0b1d2b;color:#e8f0f7;box-shadow:0 20px 60px #000c}
.lk-invite-head{display:flex;justify-content:space-between;align-items:center;padding:12px 14px;border-bottom:1px solid #17384c}
.lk-invite-head h4{margin:0;font-size:17px;color:#fff}
.lk-invite-close{width:28px;height:28px;border:0;border-radius:6px;background:transparent;color:#cfe6f1;font-size:22px;cursor:pointer}
.lk-invite-close:hover{background:#17384c;color:#fff}
.lk-invite-body{flex:1;overflow:auto;padding:10px 14px}
.lk-invite-status{color:#cfe6f1;font-size:15px;text-align:center;font-weight:600;margin:14px 0}
.lk-invite-error{color:#ffb0b8;font-size:15px;margin:8px 0}
.lk-invite-row{display:flex;align-items:center;gap:10px;padding:9px 10px;border-radius:8px;cursor:pointer}
.lk-invite-row:hover{background:#122b3b}
.lk-invite-row input{width:16px;height:16px;accent-color:#2f73e8;cursor:pointer}
.lk-invite-dot{width:8px;height:8px;border-radius:50%;background:#617883;flex-shrink:0}
.lk-invite-dot.on{background:#4ade80;box-shadow:0 0 6px #4ade80}
.lk-invite-name{font-size:16px;color:#e8f0f7;font-weight:600}
.lk-invite-foot{padding:12px 14px;border-top:1px solid #17384c;display:flex;justify-content:flex-end}
.lk-invite-foot button{border:1px solid #2f73e8;border-radius:8px;background:#2f73e8;color:#fff;padding:9px 18px;cursor:pointer;font-size:16px}
.lk-invite-foot button:disabled{opacity:.5;cursor:not-allowed}
@media(max-width:760px){.livekit-layout{grid-template-columns:minmax(0,1fr)}.livekit-roster{display:none}.livekit-self-preview{position:static;width:100%;min-height:240px;margin-top:10px}.livekit-self-preview.solo{min-height:240px}}
</style>
