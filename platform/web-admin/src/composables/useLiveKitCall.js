// 音视频会议单例：通话连接（LiveKit Room）独立于组件生命周期存在。
// 这样开启会议后，组件可在「全屏会议视图」与「右下角小窗」之间切换/卸载，连接不断。
import { ref, computed } from 'vue'
import { getSessionToken, useAuth } from './useAuth.js'

// 登录账号本名（如 zgy / ygz），用于会议内显示，避免与会者被统称为「参会者」。
const { username: authUsername } = useAuth()

const active = ref(false)            // 是否处于会议中
const connected = ref(false)         // 是否已连上信令
const stateText = ref('正在准备通话…')
const error = ref('')
const participants = ref([])         // [{ identity, name, audio, video }]
const muted = ref(false)
const cameraOff = ref(false)
const roomId = ref('')
const meta = ref({ participantName: '指挥员', clientType: 'web', callType: 'WEB_APP', maxParticipants: 6, invitedUsers: [], requireApproval: false })
const pipMode = ref(false)           // pip 小窗只显示本机摄像头，不渲染远端视频
const isHost = ref(false)            // 当前用户是否是会议创建人
const mediaUnavailable = ref(false)  // 当前环境无法采集摄像头/麦克风（如 HTTP 局域网），入会时本地音视频关闭
let room = null                       // LiveKit Room 实例（非响应式）
let localVideoEl = null
let remoteGridEl = null
const remoteContainers = new Map()    // identity -> 该远端参与者的 video 挂载容器
const pendingRemoteTracks = new Map() // identity -> 容器就绪前暂存的视频轨道，待容器出现后补挂
let currentCallOpts = null            // 最近一次 startCall 的参数，用于退出时上报结束
let leaving = false                   // 防止 room.disconnect() 触发 Disconnected 后重复进入 leaveCall
const ACTIVE_KEY = 'rescue-lk-active' // 同标签页会议互斥标记（用 sessionStorage，按标签页隔离，避免同一浏览器开两个账号互相锁死）
const ACTIVE_TTL = 120000             // 2 分钟过期，避免异常关闭后永久锁死

function readActive() {
  try {
    const raw = sessionStorage.getItem(ACTIVE_KEY)
    if (!raw) return null
    const parsed = JSON.parse(raw)
    if (!parsed || Date.now() - (parsed.at || 0) > ACTIVE_TTL) { sessionStorage.removeItem(ACTIVE_KEY); return null }
    return parsed
  } catch { return null }
}
function writeActive(status, roomId) { try { sessionStorage.setItem(ACTIVE_KEY, JSON.stringify({ status, roomId: roomId || '', at: Date.now() })) } catch {} }
function clearActive() { try { sessionStorage.removeItem(ACTIVE_KEY) } catch {} }

const participantCount = computed(() => (room ? 1 + participants.value.length : 0))
const callTypeLabel = computed(() => '多人音视频会议')
const apiBase = computed(() => currentCallOpts?.apiBase || `${window.location.origin}/api`)

// 判断某个媒体元素当前是否真的还承载着这条轨道。
// LiveKit 的 track.detach() 只会把元素的 srcObject 清空，元素本身仍留在 DOM 中，
// 于是「按 data-lk 去重」会把这种空壳元素误判为已挂载，导致远端画面永久黑屏。
function elementHasTrack(el, track) {
  const stream = el?.srcObject
  const mst = track?.mediaStreamTrack
  if (!stream || !mst) return false
  try { return stream.getTracks().some(t => t.id === mst.id) } catch { return false }
}
// 彻底释放一个媒体元素：先断开流引用再移出 DOM。
// 只 remove() 不清 srcObject，元素虽被移除但轨道引用仍在，部分 WebView 不会回收摄像头句柄；
// 只清 srcObject 不 remove()，空壳 <video> 会继续占着 flex 布局的一半宽度。两者必须都做。
// 注意：这里不 stop() 轨道 —— 轨道生命周期由 LiveKit 管理，擅自 stop 会误伤仍在复用的轨道。
function disposeMediaElement(el) {
  if (!el) return
  try { if (el.srcObject) el.srcObject = null } catch (_) {}
  try { el.pause?.() } catch (_) {}
  try { el.remove() } catch (_) {}
}

function attachTrack(track, target) {
  if (!target || !track) return
  // 视频轨道用 video 元素去重；音频轨道统一用 audio 元素去重
  const tag = track.kind === 'audio' ? 'audio' : 'video'
  // 去重键必须是「轨道类型」，绝不能用 sid。
  // 本地轨道发布前 sid 为空、发布后才拿到 sid，若用 sid 作键，同一条轨道会被挂载两次
  // （先 data-lk="video"、再 data-lk="<真实sid>"）。两个 <video> 在 flex 容器里各占 50% 宽度，
  // 正是「关闭摄像头后画面只剩一半」的根因；残留元素还会继续占用摄像头句柄，
  // 反复开关后 getUserMedia 抛 NotReadableError，表现为摄像头再也打不开。
  // 一个容器同时只需要一个 video 和一个 audio。
  const exist = target.querySelector(`${tag}[data-lk-kind="${tag}"]`)
  if (exist) {
    if (elementHasTrack(exist, track)) {
      // 已正常挂载：只补一次播放，避免被浏览器暂停后一直停在首帧
      if (exist.paused) { const p = exist.play?.(); if (p && typeof p.catch === 'function') p.catch(() => {}) }
      return
    }
    // 换轨，或空壳元素（srcObject 已被 detach 清空）：彻底释放后重建，否则画面永久黑屏或只显示半幅
    console.warn('[LK] 清理失效的媒体元素后重新挂载', { kind: track.kind, sid: track.sid || '(本地尚未发布)' })
    disposeMediaElement(exist)
  }
  // 兜底：清掉任何历史遗留的同类型元素（反复开关摄像头时可能已堆积多个）
  for (const stale of [...target.querySelectorAll(`${tag}[data-lk-kind="${tag}"]`)]) disposeMediaElement(stale)
  const el = track.attach()
  el.dataset.lk = tag
  el.dataset.lkKind = tag
  el.classList.add('lk-attached-video')
  if (el instanceof HTMLVideoElement) {
    el.autoplay = true
    el.playsInline = true
    el.muted = true
  }
  if (el instanceof HTMLAudioElement) {
    el.autoplay = true
    el.muted = false
  }
  // 必须先插入 DOM，再触发 play()； detached 元素上 play() 在部分浏览器会失败，导致远端画面黑屏。
  target.appendChild(el)
  if (el instanceof HTMLVideoElement || el instanceof HTMLAudioElement) {
    const tryPlay = () => {
      const p = el.play?.()
      if (p && typeof p.catch === 'function') p.catch(() => {})
    }
    tryPlay()
    el.addEventListener('loadedmetadata', tryPlay, { once: true })
    el.addEventListener('canplay', tryPlay, { once: true })
    // 远端 MediaStreamTrack 刚订阅时可能是 muted，等真正来流(unmute)时再 play 兜底
    const msTrack = track?.mediaStreamTrack
    if (msTrack) {
      if (!msTrack.muted) tryPlay()
      msTrack.addEventListener?.('unmute', tryPlay, { once: true })
    }
  }
}
function detachTrack(track) {
  if (!track) return
  // track.detach() 只把元素的 srcObject 清空，元素本身仍留在 DOM 里。
  // 残留的空壳 <video> 会继续占着 flex 容器的布局宽度，表现为「摄像头已关、画面却还剩一块」，
  // 且它会一直持有已停止轨道的引用，反复开关后摄像头句柄无法回收。所以这里连元素一起彻底释放。
  try {
    const els = track.attachedElements ? [...track.attachedElements] : []
    for (const el of els) disposeMediaElement(el)
  } catch (_) {}
  try { track.detach?.() } catch (_) {}
}
function attachRemoteTrack(track, identity) {
  if (!identity) return
  const target = remoteContainers.get(identity)
  if (target) {
    attachTrack(track, target)
    console.info('[LK] 已挂载远端轨道到容器', { who: identity, kind: track.kind })
  } else {
    console.info('[LK] 容器未就绪，轨道暂存待补挂', { who: identity, kind: track.kind })
    // 容器尚未渲染：先暂存，待 setRemoteContainer 注册该 identity 的容器后补挂，
    // 避免「先收到轨道、后渲染卡片」竞态下远端视频永久黑屏（主持人先入会时常见）。
    const arr = pendingRemoteTracks.get(identity) || []
    arr.push(track)
    pendingRemoteTracks.set(identity, arr)
  }
}
function scheduleReattach(delay = 800) {
  // 连接建立后分阶段多次整体重挂远端轨道，覆盖「容器就绪晚于轨道到达」「浏览器未自动播放」等竞态，
  // 任一阶段漏挂都会在后续重试中被补齐，避免远端画面长期黑屏。
  const delays = [delay, 1600, 3200, 5200]
  for (const d of delays) {
    setTimeout(() => { if (room && !pipMode.value) reattachRemote() }, d)
  }
  // 自检：入会 6 秒后把每个远端画面的真实渲染状态打到控制台，便于一眼定位黑屏原因
  setTimeout(() => {
    if (!room) return
    for (const p of room.remoteParticipants.values()) {
      const target = remoteContainers.get(p.identity)
      const v = target?.querySelector('video')
      console.info('[LK] 远端画面自检', {
        who: p.identity,
        容器已注册: Boolean(target),
        video元素: Boolean(v),
        已暂停: v?.paused,
        分辨率: v ? `${v.videoWidth}x${v.videoHeight}` : '-',
        readyState: v?.readyState,
        有媒体流: Boolean(v?.srcObject),
        发布视频数: p.videoTrackPublications.size,
      })
    }
  }, 6000)
}
function reattachRemote() {
  if (pipMode.value || !room) return
  for (const p of room.remoteParticipants.values()) {
    const target = remoteContainers.get(p.identity)
    if (!target) continue
    for (const pub of p.videoTrackPublications.values()) if (pub.track) attachTrack(pub.track, target)
    for (const pub of p.audioTrackPublications.values()) if (pub.track) attachTrack(pub.track, target)
    // 兜底：已挂载但处于 paused 状态的音视频元素强制继续播放
    for (const el of target.querySelectorAll('video, audio')) {
      if (el.paused) {
        const p = el.play?.()
        if (p && typeof p.catch === 'function') p.catch(() => {})
      }
    }
  }
}
function registerLocal() {
  if (!room || !room.localParticipant || !localVideoEl) return
  for (const pub of room.localParticipant.videoTrackPublications.values()) if (pub.track) attachTrack(pub.track, localVideoEl)
}
function registerRemote() { reattachRemote() }
function unregisterLocal() { if (room) for (const pub of room.localParticipant.videoTrackPublications.values()) if (pub.track) detachTrack(pub.track) }
function unregisterRemote() { if (room) for (const p of room.remoteParticipants.values()) for (const pub of p.videoTrackPublications.values()) if (pub.track) detachTrack(pub.track) }
function setRemoteContainer(identity, el) {
  if (!identity) return
  if (el) {
    remoteContainers.set(identity, el)
    // 容器就绪时，立即挂载该参与者已有的视频轨道
    if (room) {
      const p = room.remoteParticipants.get(identity)
      if (p) {
        for (const pub of p.videoTrackPublications.values()) {
          if (pub.track) attachTrack(pub.track, el)
        }
      }
    }
    // 补挂竞态期间暂存的轨道
    const pend = pendingRemoteTracks.get(identity)
    if (pend && pend.length) {
      pendingRemoteTracks.delete(identity)
      for (const t of pend) attachTrack(t, el)
    }
  } else {
    remoteContainers.delete(identity)
    pendingRemoteTracks.delete(identity)
  }
}

// 注意：这里绝不能再对轨道调用 detach()。
// 组件挂载顺序是「v-for 的 ref 先挂载轨道 → onMounted 才执行 setLocalEl/setRemoteEl」，
// 若此处 detach，会把刚挂好的元素 srcObject 清空、只留空壳 <video>，
// 随后重挂又被 data-lk 去重拦住，最终表现为「远端只有黑框、永远出不来画面」。
function setLocalEl(el) {
  if (el) {
    localVideoEl = el
    registerLocal()
  } else {
    localVideoEl = null
  }
}
function setRemoteEl(el) {
  if (el) {
    remoteGridEl = el
    registerRemote()
  } else {
    remoteGridEl = null
  }
}

function upsertParticipant(identity, name, media = {}) {
  if (!identity) return
  const previous = participants.value.find(item => item.identity === identity)
  const record = {
    identity,
    name: name || identity,
    audio: media.audio ?? previous?.audio ?? false,
    video: media.video ?? previous?.video ?? false,
    hasVideo: media.hasVideo ?? previous?.hasVideo ?? false,
    isHost: media.isHost ?? previous?.isHost ?? false,
  }
  participants.value = previous ? participants.value.map(item => item.identity === record.identity ? record : item) : [...participants.value, record]
}
function removeParticipant(identity) {
  remoteContainers.delete(identity)
  participants.value = participants.value.filter(item => item.identity !== identity)
}

async function recordMeetingStart(opts) {
  if (!opts || !opts.roomId) return
  try {
    const endpoint = opts.apiBase || `${window.location.origin}/api`
    const token = opts.sessionToken || getSessionToken()
    const res = await fetch(`${endpoint}/livekit/meeting/start`, {
      method: 'POST',
      headers: { 'content-type': 'application/json', Authorization: `Bearer ${token}` },
      body: JSON.stringify({ roomId: opts.roomId, participantName: opts.participantName, maxParticipants: opts.maxParticipants, create: Boolean(opts.createMeeting), invitedUsers: opts.invitedUsers || [], requireApproval: opts.requireApproval }),
    })
    if (!res.ok) console.warn('[会议记录] 创建会议落库失败：', res.status, await res.text().catch(() => ''))
  } catch (e) { console.warn('[会议记录] 创建会议落库请求异常：', e) }
}
async function recordMeetingEnd(opts) {
  if (!opts || !opts.roomId) return
  try {
    const endpoint = opts.apiBase || `${window.location.origin}/api`
    const token = opts.sessionToken || getSessionToken()
    const res = await fetch(`${endpoint}/livekit/meeting/end`, {
      method: 'POST',
      headers: { 'content-type': 'application/json', Authorization: `Bearer ${token}` },
      body: JSON.stringify({ roomId: opts.roomId }),
    })
    if (!res.ok) console.warn('[会议记录] 结束会议落库失败：', res.status, await res.text().catch(() => ''))
  } catch (e) { console.warn('[会议记录] 结束会议落库请求异常：', e) }
}

// 当承载会议的页面被关闭/卸载（关闭浏览器标签、App 销毁内嵌 web-view）时，
// 自动断开房间以释放摄像头/麦克风设备。否则 Android WebView 销毁后常不释放摄像头，
// 再次进入会议时 getUserMedia 抛 NotReadableError（"Could not start video source" / 设备忙）。
let pageHideBound = false
function bindAutoLeave() {
  if (pageHideBound || typeof window === 'undefined') return
  pageHideBound = true
  const handler = () => { try { leaveCall() } catch (_) {} }
  window.addEventListener('pagehide', handler)
  window.addEventListener('beforeunload', handler)
}

async function startCall(opts) {
  try {
    error.value = ''
    if (import.meta.env.VITE_DEMO_DATA === 'true' && new URLSearchParams(window.location.search).get('demo') === '1')
      throw new Error('演示模式不创建或加入真实会议；不会请求后台或采集音视频')
    // 被 App 以 web-view / iframe 嵌入时，本就是独立浏览上下文，不存在「同一浏览器另一个标签页」；
    // 且 App 退出会议走原生 navigateBack（不触发网页端 clearActive）易残留假锁，故跳过 sessionStorage 互斥检测，避免误报。
    const embeddedApp = typeof window !== 'undefined' && new URLSearchParams(window.location.search).get('clientType') === 'app'
    const existing = embeddedApp ? null : readActive()
    if (existing && existing.status) throw new Error(`检测到另一个浏览器标签页正在会议中（房间：${existing.roomId || '未知'}），请先退出该标签页。如果标签页已关闭，请等待 2 分钟后重试。`)
    if (active.value || room) throw new Error('当前已经在一个会议中，请先退出当前会议再加入/创建新房间')
    // 摄像头/麦克风依赖安全上下文（HTTPS 或 localhost）。若当前是 HTTP 局域网地址，浏览器禁止采集媒体，
    // 但 LiveKit 房间本身仍可连接——降级为「无本地音视频」入会，而不是整体拒绝。
    const mediaReady = Boolean(window.isSecureContext && navigator.mediaDevices?.getUserMedia)
    mediaUnavailable.value = !mediaReady
    const sessionToken = opts.sessionToken || getSessionToken()
    if (!opts.handoffCode && !sessionToken) throw new Error('登录会话已失效，请返回登录页重新登录')
    // 以登录账号本名作为入会显示名（避免与会者被统称为「参会者」/「指挥员」等）；
    // 缺省再回退到调用方传入的 participantName，最后兜底为「我」。
    const selfName = (authUsername.value && authUsername.value.trim()) || opts.participantName || opts.username || '我'
    opts = { ...opts, participantName: selfName }
    writeActive('pending', opts.roomId)
    const exchange = Boolean(opts.handoffCode)
    const body = exchange
      ? { code: opts.handoffCode }
      : { roomId: opts.roomId, callType: opts.callType, clientType: opts.clientType, participantName: opts.participantName, maxParticipants: opts.maxParticipants, startWithMic: opts.startWithMic, startWithCamera: opts.startWithCamera, invitedUsers: opts.invitedUsers, requireApproval: opts.requireApproval }
    const endpoint = opts.apiBase || `${window.location.origin}/api`
    const response = await fetch(`${endpoint}/livekit/${exchange ? 'exchange' : 'token'}`, {
      method: 'POST',
      headers: { 'content-type': 'application/json', ...(exchange ? {} : { Authorization: `Bearer ${sessionToken}` }) },
      body: JSON.stringify(body),
    })
    const payload = await response.json().catch(() => ({}))
    if (!response.ok) throw new Error(payload.message || `Token 请求失败（${response.status}）`)
    if (!payload.enabled) throw new Error(payload.message || 'LiveKit 尚未配置')
    const livekit = await import('livekit-client')
    const RoomEvent = livekit.RoomEvent
    // 指挥调度场景参会人数少，关闭 adaptiveStream/dynacast，由订阅端常开全量视频订阅，
    // 避免 SFU 按订阅端可视尺寸「暂停」视频层下发导致某一端远端画面长期黑屏。
    room = new livekit.Room({ adaptiveStream: false, dynacast: false })
    room.on(RoomEvent.TrackSubscribed, (track, _pub, participant) => {
      console.info('[LK] 订阅到远端轨道', { who: participant.identity, kind: track.kind, sid: track.sid, muted: track.mediaStreamTrack?.muted })
      if (track.kind === 'video') {
        if (!pipMode.value) attachRemoteTrack(track, participant.identity)
        upsertParticipant(participant.identity, participant.name || participant.identity, { video: true, hasVideo: true, isHost: participant.metadata === 'host' })
      } else if (track.kind === 'audio') {
        if (!pipMode.value) attachRemoteTrack(track, participant.identity)
        upsertParticipant(participant.identity, participant.name || participant.identity, { audio: true, isHost: participant.metadata === 'host' })
      }
    })
    // 远端发布轨道时强制订阅（默认 autoSubscribe 已开，这里再兜一层，避免某些情况下漏订阅）
    room.on(RoomEvent.TrackPublished, (pub, participant) => {
      console.info('[LK] 远端发布轨道', { who: participant.identity, kind: pub.kind, sid: pub.trackSid, subscribed: pub.isSubscribed })
      try { if (!pub.isSubscribed) pub.setSubscribed(true) } catch (e) { console.warn('[LK] 强制订阅失败', e) }
    })
    room.on(RoomEvent.TrackSubscriptionFailed, (sid, participant) => {
      console.error('[LK] 订阅远端轨道失败', { who: participant?.identity, sid })
    })
    room.on(RoomEvent.TrackUnsubscribed, (track, _pub, participant) => {
      detachTrack(track)
      if (!participant) return
      if (track.kind === 'video') {
        upsertParticipant(participant.identity, participant.name || participant.identity, { video: false, hasVideo: false, isHost: participant.metadata === 'host' })
      } else if (track.kind === 'audio') {
        upsertParticipant(participant.identity, participant.name || participant.identity, { audio: false, isHost: participant.metadata === 'host' })
      }
    })
    room.on(RoomEvent.LocalTrackPublished, (pub) => {
      if (pub.track?.kind === 'video' && localVideoEl) registerLocal()
      if (pub.track?.kind === 'audio') muted.value = false
    })
    room.on(RoomEvent.LocalTrackUnpublished, (pub) => {
      if (pub.track?.kind === 'video') { if (pub.track) detachTrack(pub.track); cameraOff.value = true }
      if (pub.track?.kind === 'audio') muted.value = true
    })
    room.on(RoomEvent.ParticipantConnected, p => {
      upsertParticipant(p.identity, p.name || p.identity, { isHost: p.metadata === 'host' })
      // 新加入者可能已发布轨道，同步一次
      for (const pub of p.videoTrackPublications.values()) {
        if (pub.track) {
          if (!pipMode.value) attachRemoteTrack(pub.track, p.identity)
          upsertParticipant(p.identity, p.name || p.identity, { video: true, hasVideo: true, isHost: p.metadata === 'host' })
        }
      }
      for (const pub of p.audioTrackPublications.values()) {
        if (pub.track) {
          if (!pipMode.value) attachRemoteTrack(pub.track, p.identity)
          upsertParticipant(p.identity, p.name || p.identity, { audio: true, isHost: p.metadata === 'host' })
        }
      }
    })
    // 主持人标记通过参与者元数据（'host'）广播，无需后端改动；此处同步远端变更
    room.on(RoomEvent.ParticipantMetadataChanged, (metadata, participant) => {
      if (!participant) return
      const host = metadata === 'host'
      const exists = participants.value.some(i => i.identity === participant.identity)
      if (exists) {
        participants.value = participants.value.map(i => i.identity === participant.identity ? { ...i, isHost: host } : i)
      }
    })
    room.on(RoomEvent.ParticipantDisconnected, p => removeParticipant(p.identity))
    room.on(RoomEvent.Disconnected, () => { connected.value = false; stateText.value = '通话已断开'; leaveCall() })
    stateText.value = '正在连接 LiveKit…'
    await room.connect(payload.url, payload.token)
    bindAutoLeave()
    // 暴露断开钩子，供 App 原生退出按钮在 navigateBack 前调用，确保释放摄像头/麦克风设备
    // （Android WebView 销毁不一定触发 pagehide，不主动断开会导致下次进会议设备忙）。
    if (typeof window !== 'undefined') { try { window.__rescueLeaveCall = leaveCall } catch (_) {} }
    connected.value = true
    stateText.value = '已连接，等待其他参与者加入'
    if (mediaUnavailable.value) {
      stateText.value = '已连接（当前环境无法使用摄像头/麦克风，仅能查看他人画面）'
      // 环境无法采集媒体：本地麦克风/摄像头实际都不可用，UI 状态应与实际一致（视为关闭）
      muted.value = true
      cameraOff.value = true
    } else {
      // 入会默认：麦克风开、摄像头关（由 startWithMic / startWithCamera 决定）。
      // 注意状态语义：muted=true 表示「已静音（麦克风关）」，cameraOff=true 表示「摄像头关」。
      // tryEnableMic/tryEnableCamera 返回 true 表示「成功开启」，因此这里必须取反再赋给 muted/cameraOff，
      // 否则会出现「摄像头实际开着、按键却显示关」（状态与轨道相反）的 bug。失败为非致命，不弹错误横幅。
      if (opts.startWithMic) {
        muted.value = !(await tryEnableMic())           // 开麦成功 → 不静音；失败 → 静音
      } else {
        try { await room.localParticipant.setMicrophoneEnabled(false) } catch (_) {}
        muted.value = true
      }
      if (opts.startWithCamera) {
        cameraOff.value = !(await tryEnableCamera())    // 开摄像头成功 → cameraOff=false；失败 → cameraOff=true
      } else {
        try { await room.localParticipant.setCameraEnabled(false) } catch (_) {}
        cameraOff.value = true
      }
    }
    roomId.value = opts.roomId
    meta.value = { participantName: opts.participantName, clientType: opts.clientType, callType: opts.callType, maxParticipants: opts.maxParticipants, invitedUsers: opts.invitedUsers, requireApproval: opts.requireApproval }
    active.value = true
    isHost.value = Boolean(opts.createMeeting)
    // 创建者把自己的参与者元数据标记为 'host'，其他端据此显示「主持人」标签（无需后端改动）。
    if (isHost.value) {
      try { await room.localParticipant.setMetadata('host') } catch (e) { console.warn('[LK] 设置主持人元数据失败', e) }
    }
    currentCallOpts = opts
    writeActive('active', opts.roomId)
    if (localVideoEl) registerLocal()
    if (remoteGridEl) registerRemote()
    // 初始同步：把已在房间内的远端参与者和轨道登记进来
    for (const p of room.remoteParticipants.values()) {
      upsertParticipant(p.identity, p.name || p.identity, { isHost: p.metadata === 'host' })
      for (const pub of p.videoTrackPublications.values()) {
        if (pub.track) {
          if (!pipMode.value) attachRemoteTrack(pub.track, p.identity)
          upsertParticipant(p.identity, p.name || p.identity, { video: true, hasVideo: true, isHost: p.metadata === 'host' })
        }
      }
      for (const pub of p.audioTrackPublications.values()) {
        if (pub.track) {
          if (!pipMode.value) attachRemoteTrack(pub.track, p.identity)
          upsertParticipant(p.identity, p.name || p.identity, { audio: true, isHost: p.metadata === 'host' })
        }
      }
    }
    // 兜底：连接建立后稍等片刻再整体重挂一次远端轨道，覆盖任何时序竞态导致的漏挂
    scheduleReattach(800)
    recordMeetingStart(opts)
  } catch (cause) {
    clearActive()
    isHost.value = false
    const raw = cause?.message || String(cause) || ''
    // LiveKit server 返回 500 并关闭 ws 时，SDK 只暴露外层 "could not establish signal connection"，
    // 真正原因常在服务端日志。这里把常见原因映射成中文，避免用户看到原始 WebSocket 错误。
    if (/room has exceeded its max participants|exceeded its max participants|max participants/i.test(raw)) {
      error.value = '房间人数已满，无法加入。请让会议创建者退出当前 1 对 1 房间后重新发起群会议，或在创建会议时选择更大的人数上限。'
    } else if (/websocket error|signal connection|could not establish/i.test(raw)) {
      error.value = '无法连接会议服务器，请检查网络或稍后重试。'
    } else {
      error.value = raw || '无法建立通话'
    }
    stateText.value = '通话不可用'
    active.value = false
  }
}
async function leaveCall() {
  if (leaving) return
  leaving = true
  try {
    if (typeof window !== 'undefined') { try { delete window.__rescueLeaveCall } catch (_) {} }
    clearActive()
    unregisterLocal()
    unregisterRemote()
    const currentRoom = room
    room = null
    // 先置空，再断开，避免 LiveKit 的 Disconnected 事件再次递归调用本方法。
    if (currentRoom) { try { await currentRoom.disconnect() } catch (_) {} }
    participants.value = []
    connected.value = false
    active.value = false
    isHost.value = false
    mediaUnavailable.value = false
    roomId.value = ''
    meta.value = { participantName: '指挥员', clientType: 'web', callType: 'WEB_APP', maxParticipants: 6, invitedUsers: [], requireApproval: false }
    stateText.value = '通话已结束'
    error.value = ''
    localVideoEl = null
    remoteGridEl = null
    remoteContainers.clear()
    pendingRemoteTracks.clear()
    currentCallOpts = null
  } finally {
    leaving = false
  }
}
async function closeMeeting() {
  if (!isHost.value) { await leaveCall(); return }
  const opts = currentCallOpts
  try {
    const endpoint = opts?.apiBase || `${window.location.origin}/api`
    const token = opts?.sessionToken || getSessionToken()
    const res = await fetch(`${endpoint}/livekit/meeting/close`, {
      method: 'POST',
      headers: { 'content-type': 'application/json', Authorization: `Bearer ${token}` },
      body: JSON.stringify({ roomId: opts?.roomId || roomId.value }),
    })
    if (!res.ok) console.warn('[会议关闭] 服务端结束会议失败：', res.status, await res.text().catch(() => ''))
  } catch (e) { console.warn('[会议关闭] 结束会议请求异常：', e) }
  await leaveCall()
}
// 启用本地轨道前，先解除并停止已存在的同类型本地轨道。
// 否则上一轮「半创建 / 未干净释放」的视频轨道会一直占用摄像头设备，
// 导致 LiveKit 再次 setCameraEnabled 时底层 getUserMedia 抛 NotReadableError（"Could not start video source"）。
async function releaseLocalTrack(kind) {
  if (!room || !room.localParticipant) return
  try {
    const pubs = kind === 'video'
      ? [...room.localParticipant.videoTrackPublications.values()]
      : [...room.localParticipant.audioTrackPublications.values()]
    for (const pub of pubs) {
      if (!pub?.track) continue
      try { await room.localParticipant.unpublishTrack(pub.track, { stop: true }) } catch (_) {}
    }
  } catch (_) {}
}

// 把底层 getUserMedia 的 DOMException（常被 LiveKit 包成 "Could not start video source"）翻译成可操作中文提示。
// 关键点：真实错误名在 e.cause（LiveKit 把原始 DOMException 包了一层），必须优先取 e.cause，
// 否则会把任何失败都笼统归成"设备忙"而掩盖真实原因（权限/无设备/不支持）。
let lastMediaError = null
function describeMediaError(e, kind) {
  e = e || lastMediaError
  if (!e) return '未知媒体错误'
  const cause = e.cause || e
  const name = cause.name || e.name || ''
  const msg = (cause.message || e.message || '').toString()
  const dev = kind === 'audio' ? '麦克风' : '摄像头'
  if (name === 'NotAllowedError' || name === 'SecurityError' || /denied|permission/i.test(msg))
    return `权限被拒绝。请在浏览器/手机系统设置中允许本应用使用${dev}后重试`
  if (name === 'NotFoundError' || name === 'DevicesNotFoundError' || /no (device|camera|found)/i.test(msg))
    return `未检测到${dev}设备，请确认设备已连接`
  if (name === 'NotReadableError' || name === 'TrackStartError' || /device is in use|busy|occupied/i.test(msg))
    return `${dev}被其它程序占用或硬件异常（设备忙）。请关闭其它占用${dev}的应用（其它浏览器标签、会议软件、OBS 等）后重试`
  if (name === 'OverconstrainedError' || name === 'ConstraintNotSatisfiedError')
    return `${dev}不支持所请求参数，已自动降级重试`
  if (name === 'AbortError')
    return `${dev}启动被系统中断，已自动重试`
  // 未知：原样透出真实错误名/信息（不再笼统归为"设备忙"，便于排查）
  return `无法启动${dev}（${name || '未知原因'}：${msg.slice(0, 140)}）`
}

// 强制让浏览器/WebView 重新初始化摄像头或麦克风设备，释放任何"僵尸"句柄。
// 某些情况下（尤其 Android WebView 上一次会议未干净释放）设备会被 OS 层标记为占用，
// 导致下一次 getUserMedia 抛 NotReadableError。先自行 getUserMedia 再立即 stop，
// 可促使浏览器/系统回收该句柄。失败（设备本就忙/不存在）则忽略，交由后续 releaseLocalTrack 处理。
async function hardResetDevice(kind) {
  if (typeof navigator === 'undefined' || !navigator.mediaDevices?.getUserMedia) return
  try {
    const s = await navigator.mediaDevices.getUserMedia(kind === 'audio' ? { audio: true } : { video: true })
    s.getTracks().forEach(t => { try { t.stop() } catch (_) {} })
  } catch (_) { /* 设备忙或不存在都忽略，继续走后续流程 */ }
}

// 尝试开启摄像头，返回 true=成功 / false=失败（失败原因存 lastMediaError，供调用方翻译）。
// 多次重试：每次先释放本端已发布的视频轨道 + 强制复位设备句柄，再 setCameraEnabled，
// 覆盖"上一次会议未释放导致设备忙"与"瞬时竞态"两类 NotReadableError。
async function tryEnableCamera(opts = {}) {
  if (!room) return false
  const maxAttempts = opts.maxAttempts || 3
  for (let attempt = 1; attempt <= maxAttempts; attempt++) {
    await releaseLocalTrack('video')
    await hardResetDevice('video')
    try {
      await room.localParticipant.setCameraEnabled(true)
      lastMediaError = null
      if (attempt > 1) console.warn('[LK] 摄像头第', attempt, '次尝试成功')
      return true
    } catch (e) {
      const cause = e.cause || e
      const name = cause.name || e.name || ''
      console.error('[LK] 开启摄像头失败（尝试', attempt, '/', maxAttempts, '）：', { name, message: cause.message || e.message, raw: String(e) })
      if (name === 'OverconstrainedError') { lastMediaError = e; return false } // 已是默认参数，无需再降级
      if (attempt < maxAttempts) await new Promise(r => setTimeout(r, 700 * attempt))
    }
  }
  lastMediaError = lastMediaError || new Error('摄像头启用多次重试仍失败')
  return false
}
// 尝试开启麦克风，逻辑同 tryEnableCamera。
async function tryEnableMic(opts = {}) {
  if (!room) return false
  const maxAttempts = opts.maxAttempts || 3
  for (let attempt = 1; attempt <= maxAttempts; attempt++) {
    await releaseLocalTrack('audio')
    await hardResetDevice('audio')
    try {
      await room.localParticipant.setMicrophoneEnabled(true)
      lastMediaError = null
      if (attempt > 1) console.warn('[LK] 麦克风第', attempt, '次尝试成功')
      return true
    } catch (e) {
      const cause = e.cause || e
      const name = cause.name || e.name || ''
      console.error('[LK] 开启麦克风失败（尝试', attempt, '/', maxAttempts, '）：', { name, message: cause.message || e.message, raw: String(e) })
      if (name === 'OverconstrainedError') { lastMediaError = e; return false }
      if (attempt < maxAttempts) await new Promise(r => setTimeout(r, 700 * attempt))
    }
  }
  lastMediaError = lastMediaError || new Error('麦克风启用多次重试仍失败')
  return false
}

// 摄像头/麦克风切换是异步的（内部含多次重试与设备复位，耗时可达数秒）。
// 不加锁时连续点击会产生并发的 setCameraEnabled 调用，互相打断且竞态覆盖 UI 状态，
// 最终按钮显示与实际轨道状态不一致 —— 表现为「反复关几次之后再也打不开」。互斥期间直接忽略新点击。
let cameraBusy = false
let micBusy = false

// 关闭摄像头后清掉本地预览格里的残留 <video>。
// LiveKit 的 LocalTrackUnpublished 只调 detach（清 srcObject）而不移除元素，
// 残留的空壳 <video> 仍占着布局，让人误以为「画面只关掉了一半」。
function clearLocalPreviewVideo() {
  if (!localVideoEl) return
  for (const el of [...localVideoEl.querySelectorAll('video')]) disposeMediaElement(el)
}

async function toggleMic() {
  if (!room || micBusy) return
  if (mediaUnavailable.value) { error.value = '当前环境无法使用麦克风（需通过 localhost 或 HTTPS 访问）'; return }
  // muted=true 表示当前静音(关)，点击应切换到开 → turnOn 取 muted 旧值
  const turnOn = muted.value
  micBusy = true
  try {
    if (turnOn) {
      const ok = await tryEnableMic()
      if (!ok) { error.value = '麦克风切换失败：' + describeMediaError(lastMediaError, 'audio'); return }
      muted.value = false
    } else {
      try { await room.localParticipant.setMicrophoneEnabled(false) } catch (_) {}
      muted.value = true
    }
  } finally { micBusy = false }
}
async function toggleCamera() {
  if (!room || cameraBusy) return
  if (mediaUnavailable.value) { error.value = '当前环境无法使用摄像头（需通过 localhost 或 HTTPS 访问）'; return }
  // cameraOff=true 表示当前关闭，点击应切换到开 → turnOn 取 cameraOff 旧值
  const turnOn = cameraOff.value
  cameraBusy = true
  try {
    if (turnOn) {
      const ok = await tryEnableCamera()
      if (!ok) { error.value = '摄像头切换失败：' + describeMediaError(lastMediaError, 'video'); return }
      cameraOff.value = false
    } else {
      try { await room.localParticipant.setCameraEnabled(false) } catch (_) {}
      cameraOff.value = true
      // 立刻清掉本地预览里的残留 <video>，让占位底色/文字露出来，避免「只关掉一半画面」的观感
      clearLocalPreviewVideo()
    }
  } finally { cameraBusy = false }
}

async function inviteUsers(targets) {
  if (!roomId.value) throw new Error('当前不在会议中')
  if (!Array.isArray(targets) || targets.length === 0) throw new Error('请选择要邀请的人员')
  const token = getSessionToken()
  if (!token) throw new Error('登录会话已失效')
  const endpoint = currentCallOpts?.apiBase || `${window.location.origin}/api`
  const res = await fetch(`${endpoint}/livekit/meeting/invite`, {
    method: 'POST',
    headers: { 'content-type': 'application/json', Authorization: `Bearer ${token}` },
    body: JSON.stringify({ roomId: roomId.value, invitedUsers: targets })
  })
  if (!res.ok) {
    const text = await res.text().catch(() => '')
    throw new Error(text || `邀请失败（${res.status}）`)
  }
}

function setPipMode(value) { pipMode.value = Boolean(value) }

export function useLiveKitCall() {
  return {
    active, connected, stateText, error, participants, participantCount, muted, cameraOff, roomId, meta, callTypeLabel, isHost, mediaUnavailable, apiBase,
    startCall, leaveCall, closeMeeting, toggleMic, toggleCamera, setLocalEl, setRemoteEl, setRemoteContainer, setPipMode, inviteUsers, clearActive,
  }
}
