// 会议邀请实时推送：通过 SSE 接收其他用户发来的会议邀请，并弹窗询问是否加入。
import { ref } from 'vue'
import { getSessionToken } from './useAuth.js'
import { useLiveKitCall } from './useLiveKitCall.js'

const invite = ref(null) // 当前待处理的邀请 { roomId, host, at }
const connected = ref(false)
let eventSource = null
let reconnectTimer = null

export function useMeetingInvite() {
  return { invite, connected, startInviteListener, stopInviteListener }
}

function startInviteListener() {
  stopInviteListener()
  if (import.meta.env.VITE_DEMO_DATA === 'true'
    && typeof window !== 'undefined'
    && new URLSearchParams(window.location.search).get('demo') === '1') return
  const token = getSessionToken()
  if (!token) return
  const apiBase = import.meta.env.VITE_API_BASE || `${window.location.origin}/api`
  const url = `${apiBase}/livekit/meeting/subscribe?access_token=${encodeURIComponent(token)}`
  const es = new EventSource(url)
  eventSource = es

  es.addEventListener('connected', (e) => {
    try {
      const data = JSON.parse(e.data)
      if (data.type === 'connected') connected.value = true
    } catch {}
  })

  es.addEventListener('meeting-invitation', (e) => {
    try {
      const data = JSON.parse(e.data)
      if (data.type === 'invitation' && data.roomId) {
        const call = useLiveKitCall()
        // 已经在会议中时不再弹窗打扰
        if (call.active.value) return
        invite.value = { roomId: data.roomId, host: data.host || '未知', at: data.at || new Date().toISOString() }
      }
    } catch {}
  })

  es.onopen = () => { connected.value = true }

  es.onerror = () => {
    connected.value = false
    stopInviteListener()
    reconnectTimer = setTimeout(() => startInviteListener(), 5000)
  }
}

function stopInviteListener() {
  if (reconnectTimer) { clearTimeout(reconnectTimer); reconnectTimer = null }
  if (eventSource) { eventSource.close(); eventSource = null }
  connected.value = false
}

export async function acceptInvite() {
  const current = invite.value
  if (!current || current.joining) return
  // 进入「正在加入」状态，避免用户重复点击；失败时会把原因回填到弹窗
  invite.value = { ...current, joining: true, error: '' }
  const call = useLiveKitCall()
  if (call.active.value) { invite.value = null; return }
  try {
    await call.startCall({
      apiBase: import.meta.env.VITE_API_BASE || `${window.location.origin}/api`,
      sessionToken: getSessionToken(),
      roomId: current.roomId,
      callType: 'WEB_APP',
      clientType: 'web',
      participantName: '参会者',
      maxParticipants: 6,
      startWithMic: true,
      startWithCamera: false,
      invitedUsers: [],
      requireApproval: false,
      createMeeting: false
    })
  } catch (e) {
    // startCall 内部已把错误写入 call.error，这里仅兜底
  }
  // 给 startCall 异步流程一点时间落地状态
  await new Promise((r) => setTimeout(r, 80))
  if (call.active.value) {
    invite.value = null // 入会成功，关闭弹窗
  } else if (call.error.value) {
    invite.value = { ...current, error: call.error.value } // 失败：保留弹窗并显示原因
  } else {
    invite.value = null
  }
}

export function rejectInvite() {
  invite.value = null
}
