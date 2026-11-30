
import { onLoad } from '@dcloudio/uni-app'
import { ref } from 'vue'
import { LIVE_ROOM_API_BASE, LIVE_ROOM_WEB_URL } from '../../common/config.js'
import { request } from '../../utils/request.js'

const roomUrl = ref(''), loading = ref(true), error = ref('')
onLoad(async (options = {}) => {
  const roomId = String(options.roomId || 'command-center').replace(/[^A-Za-z0-9_-]/g, '').slice(0, 64) || 'command-center'
  const participantName = String(options.participantName || getCurrentUsername() || '移动指挥员').slice(0, 24)
  try {
    const callType = ['WEB_WEB', 'APP_APP', 'WEB_APP'].includes(options.callType) ? options.callType : 'WEB_APP'
    const maxParticipants = Math.max(2, Math.min(20, Number(options.maxParticipants || 6)))
    const invitedUsers = String(options.invitedUsers || '').split(/[,，\s]+/).map(value => value.trim()).filter(Boolean).slice(0, 20)
    const handoff = await request('/livekit/handoff', 'POST', { roomId, callType, clientType: 'app', participantName, maxParticipants, invitedUsers, requireApproval: options.requireApproval !== '0', startWithMic: options.startWithMic !== '0', startWithCamera: options.startWithCamera !== '0' })
    if (!handoff?.enabled || !handoff.code) throw new Error(handoff?.message || 'LiveKit 尚未配置')
    // 一键呼叫：通知被呼叫方（网页端会弹邀请；App 端暂无 SSE 订阅则静默忽略）
    if (options.invite) {
      request('/livekit/meeting/start', 'POST', { roomId, participantName, maxParticipants, create: true, invitedUsers: [options.invite], requireApproval: options.requireApproval !== '0' }).catch(() => {})
    }
    const base = LIVE_ROOM_WEB_URL.replace(/\?[^#]*$/, '').replace(/\/$/, '')
    const apiQuery = LIVE_ROOM_API_BASE ? `&apiBase=${encodeURIComponent(LIVE_ROOM_API_BASE)}` : ''
    roomUrl.value = `${base}/?liveRoom=1&roomId=${encodeURIComponent(roomId)}${apiQuery}&handoffCode=${encodeURIComponent(handoff.code)}&callType=${callType}&clientType=app&participantName=${encodeURIComponent(participantName)}&maxParticipants=${maxParticipants}&startWithMic=${options.startWithMic === '0' ? 0 : 1}&startWithCamera=${options.startWithCamera === '0' ? 0 : 1}`
  } catch (cause) { error.value = cause?.message || '无法打开通话页面' }
  finally { loading.value = false }
})
