<script setup>
import { ref } from 'vue'
import { API_BASE } from '../../common/config.js'
import { hasSessionToken, saveSessionToken } from '../../utils/auth.js'
import { initMeetingInvite } from '../../utils/meetingInvite.js'

const username = ref('')
const password = ref('')
const confirmPassword = ref('')
const mode = ref('login')
const showPassword = ref(false)
const busy = ref(false)
const error = ref('')
const success = ref('')

if (hasSessionToken()) uni.reLaunch({ url: '/pages/home/home' })

function switchMode(nextMode) {
  mode.value = nextMode
  error.value = ''
  success.value = ''
  confirmPassword.value = ''
}

function responseMessage(res, fallback) {
  return res?.data?.message || (typeof res?.data === 'string' ? res.data : '') || fallback
}

function submit() {
  error.value = ''
  success.value = ''
  if (!username.value.trim()) { error.value = '请输入账号。'; return }
  if (!password.value) { error.value = '请输入密码。'; return }
  if (mode.value === 'register' && password.value.length < 8) { error.value = '密码至少需要 8 位。'; return }
  if (mode.value === 'register' && password.value !== confirmPassword.value) {
    error.value = '两次输入的密码不一致。'
    return
  }

  busy.value = true; error.value = ''
  uni.request({
    url: `${API_BASE}/auth/${mode.value === 'register' ? 'register' : 'login'}`,
    method: 'POST',
    data: { username: username.value.trim(), password: password.value },
    header: { 'content-type': 'application/json' },
    success: (res) => {
      if (res.statusCode >= 200 && res.statusCode < 300) {
        if (mode.value === 'register') {
          success.value = '注册成功，请使用新账号登录。'
          mode.value = 'login'
          password.value = ''
          confirmPassword.value = ''
          return
        }
        if (res.data?.token) {
          saveSessionToken(res.data.token)
          initMeetingInvite()
          uni.reLaunch({ url: '/pages/home/home' })
        } else error.value = '登录响应无效，请稍后重试。'
      } else {
        error.value = responseMessage(res, mode.value === 'register' ? '注册失败，请稍后重试。' : '账号或密码不正确，请重试。')
      }
    },
    fail: () => { error.value = '无法连接后台。请检查网络或在“配网”页确认设备连接。' },
    complete: () => { busy.value = false },
  })
}
</script>

<template>
  <view class="page">
    <view class="bg-grid" aria-hidden="true"></view>
    <view class="orb orb-1" aria-hidden="true"></view>
    <view class="orb orb-2" aria-hidden="true"></view>

    <view class="hero">
      <view class="brand-mark" aria-hidden="true">
        <svg class="brand-svg" viewBox="0 0 48 48" fill="none">
          <path d="M24 4 41 12v11c0 10.6-6.8 18-17 21C13.8 41 7 33.6 7 23V12L24 4Z" stroke="currentColor" stroke-width="2.5"/>
          <path d="M24 15v17M15.5 23.5h17" stroke="currentColor" stroke-width="2.5" stroke-linecap="round"/>
        </svg>
      </view>
      <text class="eyebrow">JH RESCUE · COMMAND</text>
      <text class="brand">炬航</text>
      <text class="subtitle">移动救援指挥端</text>
      <view class="status" aria-hidden="true"><view class="status-dot"></view><text class="status-text">指挥链路待命</text></view>
    </view>

    <view class="card">
      <text class="title">{{ mode === 'register' ? '注册新账号' : '进入现场战情' }}</text>
      <text class="hint">{{ mode === 'register' ? '创建账号后即可登录移动救援指挥端。' : '登录后即可查看实时设备、告警、行动任务与协同记录。' }}</text>
      <text class="label">账号</text>
      <input v-model="username" class="field" placeholder="请输入账号" placeholder-class="ph" maxlength="64" autocomplete="username" />
      <text class="label">密码</text>
      <view class="password-wrap">
        <input v-model="password" class="field password-field" :password="!showPassword" :placeholder="mode === 'register' ? '至少 8 位' : '请输入密码'" placeholder-class="ph" maxlength="128" :autocomplete="mode === 'register' ? 'new-password' : 'current-password'" confirm-type="done" @confirm="submit" />
        <button class="password-toggle" type="button" @click="showPassword = !showPassword">{{ showPassword ? '隐藏' : '显示' }}</button>
      </view>
      <template v-if="mode === 'register'">
        <text class="label">确认密码</text>
        <view class="password-wrap">
          <input v-model="confirmPassword" class="field password-field" :password="!showPassword" placeholder="请再次输入密码" placeholder-class="ph" maxlength="128" autocomplete="new-password" confirm-type="done" @confirm="submit" />
        </view>
      </template>
      <text v-if="error" class="error">{{ error }}</text>
      <text v-if="success" class="success">{{ success }}</text>
      <button class="primary" :loading="busy" :disabled="busy" @click="submit">{{ busy ? (mode === 'register' ? '注册中…' : '验证中…') : (mode === 'register' ? '注册账号' : '进入指挥端') }}</button>
      <view class="switch-line">
        <text>{{ mode === 'register' ? '已有账号？' : '还没有账号？' }}</text>
        <text class="link" @click="switchMode(mode === 'register' ? 'login' : 'register')">{{ mode === 'register' ? '去登录' : '注册账号' }}</text>
      </view>
    </view>

    <text class="footer-note">本入口仅供授权救援人员使用</text>
  </view>
</template>

<style>
.page {
  min-height: 100vh;
  position: relative;
  overflow: hidden;
  display: flex;
  flex-direction: column;
  padding: 96rpx 40rpx 48rpx;
  box-sizing: border-box;
  background:
    radial-gradient(circle at 0% 0%, rgba(34, 211, 238, 0.16), transparent 32%),
    radial-gradient(circle at 100% 100%, rgba(59, 130, 246, 0.16), transparent 32%),
    linear-gradient(160deg, #020617 0%, #081426 48%, #0d1d36 100%);
  color: #e2e8f0;
}

.bg-grid {
  position: absolute;
  inset: 0;
  z-index: 0;
  background-image:
    linear-gradient(rgba(125, 211, 252, 0.05) 1px, transparent 1px),
    linear-gradient(90deg, rgba(125, 211, 252, 0.05) 1px, transparent 1px);
  background-size: 48rpx 48rpx;
  -webkit-mask-image: radial-gradient(circle at 50% 28%, #000, transparent 76%);
  mask-image: radial-gradient(circle at 50% 28%, #000, transparent 76%);
  opacity: 0.6;
}

.orb {
  position: absolute;
  border-radius: 50%;
  filter: blur(70rpx);
  z-index: 0;
  opacity: 0.5;
  animation: orb-float 16s ease-in-out infinite;
}

.orb-1 { width: 360rpx; height: 360rpx; background: rgba(34, 211, 238, 0.22); top: -70rpx; left: -90rpx; }
.orb-2 { width: 320rpx; height: 320rpx; background: rgba(59, 130, 246, 0.2); bottom: 90rpx; right: -90rpx; animation-delay: -8s; }

@keyframes orb-float {
  0%, 100% { transform: translate(0, 0); }
  50% { transform: translate(24rpx, -28rpx); }
}

.hero {
  position: relative;
  z-index: 1;
  display: flex;
  flex-direction: column;
  align-items: center;
  gap: 14rpx;
  margin: 36rpx 0 60rpx;
}

.brand-mark {
  width: 120rpx;
  height: 120rpx;
  display: flex;
  align-items: center;
  justify-content: center;
  border-radius: 32rpx;
  background: linear-gradient(145deg, rgba(34, 211, 238, 0.2), rgba(59, 130, 246, 0.12));
  border: 1rpx solid rgba(125, 211, 252, 0.5);
  box-shadow: 0 0 44rpx rgba(34, 211, 238, 0.32), inset 0 1rpx 0 rgba(255, 255, 255, 0.18);
  margin-bottom: 10rpx;
  animation: mark-pulse 4s ease-in-out infinite;
}

@keyframes mark-pulse {
  0%, 100% { box-shadow: 0 0 44rpx rgba(34, 211, 238, 0.32), inset 0 1rpx 0 rgba(255, 255, 255, 0.18); }
  50% { box-shadow: 0 0 64rpx rgba(34, 211, 238, 0.46), inset 0 1rpx 0 rgba(255, 255, 255, 0.25); }
}

.brand-svg {
  width: 62rpx;
  height: 62rpx;
  color: #7dd3fc;
  filter: drop-shadow(0 0 10rpx rgba(125, 211, 252, 0.7));
}

.eyebrow {
  color: #7dd3fc;
  font-size: 20rpx;
  letter-spacing: 5rpx;
  font-weight: 750;
  text-shadow: 0 0 16rpx rgba(125, 211, 252, 0.5);
}

.brand {
  font-size: 86rpx;
  line-height: 1;
  font-weight: 850;
  color: #ffffff;
  text-shadow: 0 0 40rpx rgba(125, 211, 252, 0.4), 0 0 80rpx rgba(34, 211, 238, 0.2);
}

.subtitle {
  font-size: 30rpx;
  color: #bae6fd;
  letter-spacing: 3rpx;
  text-shadow: 0 0 16rpx rgba(186, 230, 253, 0.25);
}

.status {
  display: flex;
  align-items: center;
  gap: 10rpx;
  margin-top: 16rpx;
  padding: 10rpx 20rpx;
  border-radius: 999rpx;
  background: rgba(15, 23, 42, 0.5);
  border: 1rpx solid rgba(125, 211, 252, 0.3);
}

.status-dot {
  width: 12rpx;
  height: 12rpx;
  border-radius: 50%;
  background: #22d3ee;
  box-shadow: 0 0 0 6rpx rgba(34, 211, 238, 0.2), 0 0 14rpx rgba(34, 211, 238, 0.7);
  animation: dot-blink 2s ease-in-out infinite;
}

@keyframes dot-blink {
  0%, 100% { opacity: 1; }
  50% { opacity: 0.45; }
}

.status-text {
  font-size: 22rpx;
  color: #7dd3fc;
  font-weight: 600;
}

.card {
  position: relative;
  z-index: 1;
  display: flex;
  flex-direction: column;
  gap: 14rpx;
  background: rgba(15, 23, 42, 0.7);
  border: 1rpx solid rgba(125, 211, 252, 0.25);
  border-radius: 28rpx;
  padding: 40rpx 34rpx;
  box-shadow: 0 30rpx 80rpx rgba(0, 0, 0, 0.42), 0 0 60rpx rgba(34, 211, 238, 0.08);
}

.title {
  font-size: 40rpx;
  font-weight: 800;
  color: #ffffff;
}

.hint {
  font-size: 24rpx;
  line-height: 1.55;
  color: #94a3b8;
  margin-bottom: 10rpx;
}

.label {
  font-size: 25rpx;
  color: #bae6fd;
  font-weight: 600;
  margin-top: 4rpx;
}

.field {
  height: 90rpx;
  box-sizing: border-box;
  background: rgba(2, 6, 23, 0.5);
  border: 1rpx solid rgba(125, 211, 252, 0.22);
  border-radius: 14rpx;
  color: #f1f5f9;
  padding: 0 22rpx;
  font-size: 29rpx;
}

.ph { color: #64748b; }

.password-wrap {
  position: relative;
}

.password-field {
  padding-right: 120rpx;
}

.password-toggle {
  position: absolute;
  right: 10rpx;
  top: 13rpx;
  height: 64rpx;
  padding: 0 16rpx;
  background: transparent;
  border: 0;
  color: #22d3ee;
  font-size: 24rpx;
}

.error {
  font-size: 24rpx;
  line-height: 1.5;
  color: #fca5a5;
  padding: 12rpx 14rpx;
  background: rgba(220, 38, 38, 0.12);
  border: 1rpx solid rgba(248, 113, 113, 0.25);
  border-radius: 10rpx;
}

.success {
  font-size: 24rpx;
  line-height: 1.5;
  color: #86efac;
  padding: 12rpx 14rpx;
  background: rgba(22, 163, 74, 0.12);
  border: 1rpx solid rgba(74, 222, 128, 0.25);
  border-radius: 10rpx;
}

.primary {
  display: flex;
  align-items: center;
  justify-content: center;
  margin-top: 18rpx;
  min-height: 90rpx;
  background: linear-gradient(100deg, #0ea5e9 0%, #22d3ee 100%);
  color: #020617;
  border: 0;
  border-radius: 14rpx;
  font-size: 30rpx;
  font-weight: 800;
  line-height: 1;
  box-shadow: 0 12rpx 32rpx rgba(14, 165, 233, 0.4), 0 0 24rpx rgba(34, 211, 238, 0.18);
}

.primary[disabled] {
  opacity: 0.5;
}

.switch-line {
  display: flex;
  justify-content: center;
  align-items: center;
  gap: 8rpx;
  margin-top: 6rpx;
  color: #94a3b8;
  font-size: 24rpx;
}

.link {
  color: #22d3ee;
  font-weight: 650;
}

.footer-note {
  position: relative;
  z-index: 1;
  text-align: center;
  margin-top: auto;
  padding-top: 36rpx;
  font-size: 22rpx;
  color: #64748b;
  letter-spacing: 1rpx;
}
</style>
