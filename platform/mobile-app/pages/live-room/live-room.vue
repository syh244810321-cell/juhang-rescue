<script setup>
import { onLoad } from '@dcloudio/uni-app'
import { ref } from 'vue'
import { LIVE_ROOM_API_BASE, LIVE_ROOM_WEB_URL } from '../../common/config.js'
import { request } from '../../utils/request.js'
import { getSessionToken, getCurrentUsername } from '../../utils/auth.js'

const roomUrl = ref(''), loading = ref(true), error = ref('')

// 非 H5（Android/iOS 原生包）下，内嵌 web-view 的 getUserMedia 不会自动弹出系统权限框，
// 必须由原生侧先申请 CAMERA / RECORD_AUDIO 运行时权限，否则摄像头/麦克风直接失败。
// #ifndef H5
function ensureAndroidMediaPermissions() {
  try {
    if (typeof plus === 'undefined' || !plus.android) return
    plus.android.requestPermissions(
      ['android.permission.CAMERA', 'android.permission.RECORD_AUDIO'],
      (res) => {
        if (res && res.deniedAlways && res.deniedAlways.length) {
          uni.showToast({ title: '请在系统设置中允许摄像头与麦克风权限', icon: 'none', duration: 3000 })
        }
      },
      (err) => { console.warn('[权限] 申请摄像头/麦克风权限失败', err) }
    )
  } catch (e) { console.warn('[权限] ensureAndroidMediaPermissions 异常', e) }
}
// #endif

// 原生退出：先通知内嵌网页断开房间、释放摄像头/麦克风，再返回 App 原生页。
// 若不主动断开，Android WebView 销毁后摄像头句柄常残留，下次进会议 getUserMedia 抛 NotReadableError（设备忙）。
// live-room 永远由 live-setup 经 navigateTo 推入，栈中必有上一页，延迟后 navigateBack 即可。
function exitRoom() {
  let called = false
  try {
    if (typeof plus !== 'undefined' && plus.webview && plus.webview.currentWebview) {
      const wv = plus.webview.currentWebview()
      const child = wv && wv.children && wv.children()[0]
      if (child && child.evalJS) { child.evalJS('if(window.__rescueLeaveCall) window.__rescueLeaveCall()'); called = true }
    }
  } catch (e) { console.warn('[退出] 通知网页断开失败', e) }
  if (!called) { try { if (typeof window !== 'undefined' && window.__rescueLeaveCall) window.__rescueLeaveCall() } catch (_) {} }
  setTimeout(() => { uni.navigateBack() }, 500)
}

onLoad(async (options = {}) => {
  // #ifndef H5
  ensureAndroidMediaPermissions()
  // #endif
  const roomId = String(options.roomId || 'command-center').replace(/[^A-Za-z0-9_-]/g, '').slice(0, 64) || 'command-center'
  const participantName = String(options.participantName || getCurrentUsername() || '移动指挥员').slice(0, 24)
  try {
    const callType = ['WEB_WEB', 'APP_APP', 'WEB_APP'].includes(options.callType) ? options.callType : 'WEB_APP'
    const rawMax = Number(options.maxParticipants ?? 6)
    const maxParticipants = rawMax <= 0 ? 0 : Math.max(2, Math.min(20, rawMax))
    const invitedUsers = String(options.invitedUsers || '').split(/[,，\s]+/).map(value => value.trim()).filter(Boolean).slice(0, 20)
    const handoff = await request('/livekit/handoff', 'POST', { roomId, callType, clientType: 'app', participantName, maxParticipants, invitedUsers, requireApproval: options.requireApproval !== '0', startWithMic: options.startWithMic !== '0', startWithCamera: options.startWithCamera === '1' })
    if (!handoff?.enabled || !handoff.code) throw new Error(handoff?.message || 'LiveKit 尚未配置')
    // 一键呼叫：通知被呼叫方（网页端会弹邀请；App 端暂无 SSE 订阅则静默忽略）
    if (options.invite) {
      request('/livekit/meeting/start', 'POST', { roomId, participantName, maxParticipants, create: true, invitedUsers: [options.invite], requireApproval: options.requireApproval !== '0' }).catch(() => {})
    }
    const base = LIVE_ROOM_WEB_URL.replace(/\?[^#]*$/, '').replace(/\/$/, '')
    const apiQuery = LIVE_ROOM_API_BASE ? `&apiBase=${encodeURIComponent(LIVE_ROOM_API_BASE)}` : ''
    const sessionToken = getSessionToken()
    const tokenQuery = sessionToken ? `&sessionToken=${encodeURIComponent(sessionToken)}` : ''
    const usernameQuery = `&username=${encodeURIComponent(getCurrentUsername() || participantName)}`
    roomUrl.value = `${base}/?liveRoom=1&roomId=${encodeURIComponent(roomId)}${apiQuery}${tokenQuery}${usernameQuery}&handoffCode=${encodeURIComponent(handoff.code)}&callType=${callType}&clientType=app&participantName=${encodeURIComponent(participantName)}&maxParticipants=${maxParticipants}&startWithMic=${options.startWithMic === '0' ? 0 : 1}&startWithCamera=${options.startWithCamera === '1' ? 1 : 0}`
  } catch (cause) { error.value = cause?.message || '无法打开通话页面' }
  finally { loading.value = false }
})
</script>

<template>
  <view class="room-page">
    <view v-if="loading" class="state">正在准备安全通话链接…</view>
    <view v-else-if="error" class="state error">{{ error }}<button @click="uni.navigateBack()">返回</button></view>
    <template v-else>
      <!-- #ifdef H5 -->
      <iframe :src="roomUrl" class="room-iframe" allow="camera; microphone; display-capture; autoplay"></iframe>
      <view class="exit-cover"><button class="exit-btn" @click="exitRoom">退出会议</button></view>
      <!-- #endif -->
      <!-- #ifndef H5 -->
      <web-view :src="roomUrl" />
      <cover-view class="exit-cover"><cover-view class="exit-btn" @click="exitRoom">退出会议</cover-view></cover-view>
      <!-- #endif -->
    </template>
  </view>
</template>

<style scoped>
.room-page,.room-page web-view{width:100%;height:100vh;background:#071522}.room-iframe{width:100%;height:100vh;border:0;background:#071522}.state{display:flex;height:100vh;align-items:center;justify-content:center;flex-direction:column;gap:18rpx;color:#a9c7d7;font-size:25rpx}.state.error{color:#ffadb5}.state button{padding:12rpx 28rpx;border:0;border-radius:10rpx;background:#1a6b87;color:#fff}
/* 原生退出按钮：浮在 web-view 之上（App 用 cover-view，H5 用普通 view），统一从 App 侧关闭房间返回原生页 */
.exit-cover{position:fixed;top:14rpx;right:18rpx;z-index:999}
.exit-btn{display:flex;align-items:center;justify-content:center;padding:10rpx 24rpx;border-radius:12rpx;background:rgba(8,21,34,.82);color:#ffd2d6;border:1rpx solid #b5404d;font-size:24rpx;font-weight:700;line-height:1}
</style>
