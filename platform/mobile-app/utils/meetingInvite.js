// 全局会议邀请订阅（App 端被叫提醒）
// 原理：登录后开一条 SSE 长连接到后端 /livekit/meeting/subscribe，
// 后端在有人邀请当前账号时推送 meeting-invitation 事件，这里弹出来电弹窗。
// 注意：SSE 依赖 EventSource（浏览器/H5 运行环境自带）。uni-app 纯原生 App 运行时不带
// EventSource，会优雅跳过（需真机推送时应改用 uni-push 或 WebSocket，后端已支持 SSE 通道）。
import { API_BASE } from '../common/config.js'
import { getSessionToken, hasSessionToken } from './auth.js'
import { request } from './request.js'

let es = null
let retryTimer = null
let handling = false

function buildUrl() {
  const token = getSessionToken()
  const root = API_BASE.replace(/\/$/, '')
  return `${root}/livekit/meeting/subscribe?access_token=${encodeURIComponent(token)}`
}

async function acceptInvite(roomId, host) {
  let myName = '移动指挥员'
  try {
    const me = await request('/auth/me')
    if (me && (me.username || me.displayName)) myName = me.username || me.displayName
  } catch (e) { /* 用默认名继续 */ }
  try {
    const handoff = await request('/livekit/handoff', 'POST', {
      roomId,
      callType: 'WEB_APP',
      clientType: 'app',
      participantName: myName,
      maxParticipants: 2,
      invitedUsers: [],
      requireApproval: false,
      startWithMic: true,
      startWithCamera: false,
    })
    if (!handoff || !handoff.enabled || !handoff.code) {
      uni.showToast({ title: handoff && handoff.message ? handoff.message : '无法加入通话', icon: 'none' })
      return
    }
    const q = [
      'roomId=' + encodeURIComponent(roomId),
      'callType=WEB_APP',
      'clientType=app',
      'participantName=' + encodeURIComponent(myName),
      'maxParticipants=2',
      'invitedUsers=',
      'requireApproval=0',
      'startWithMic=1',
      'startWithCamera=0',
      'handoffCode=' + encodeURIComponent(handoff.code),
    ].join('&')
    uni.navigateTo({ url: '/pages/live-room/live-room?' + q })
  } catch (e) {
    uni.showToast({ title: (e && e.message) ? e.message : '接听失败', icon: 'none' })
  }
}

function handleInvitation(data) {
  if (handling) return
  const roomId = data && data.roomId
  const host = (data && data.host) || '对方'
  if (!roomId) return
  handling = true
  uni.showModal({
    title: '视频通话邀请',
    content: `来自「${host}」的视频通话，是否接听？`,
    confirmText: '接听',
    cancelText: '拒绝',
    success: (res) => {
      if (res.confirm) acceptInvite(roomId, host)
      handling = false
    },
    fail: () => { handling = false },
  })
}

function connect() {
  if (!hasSessionToken()) return
  if (es) { try { es.close() } catch (e) {} es = null }
  if (typeof EventSource === 'undefined') return // 当前平台不支持 SSE（如纯原生 App），H5 可用
  try {
    es = new EventSource(buildUrl())
  } catch (e) {
    return
  }
  es.addEventListener('connected', () => {})
  es.addEventListener('meeting-invitation', (ev) => {
    try { handleInvitation(JSON.parse(ev.data)) } catch (e) {}
  })
  es.onerror = () => {
    try { es.close() } catch (e) {}
    es = null
    if (retryTimer) clearTimeout(retryTimer)
    if (hasSessionToken()) retryTimer = setTimeout(connect, 5000)
  }
}

export function initMeetingInvite() {
  if (!hasSessionToken()) return
  if (retryTimer) { clearTimeout(retryTimer); retryTimer = null }
  connect()
}

export function closeMeetingInvite() {
  if (retryTimer) { clearTimeout(retryTimer); retryTimer = null }
  if (es) { try { es.close() } catch (e) {} es = null }
}
