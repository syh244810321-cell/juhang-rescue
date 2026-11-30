<script setup>
import { onMounted, ref } from 'vue'
import { request } from '../../utils/request.js'
import { clearSessionToken } from '../../utils/auth.js'

const profile = ref(null)
const loading = ref(true)
const busy = ref(false)
const currentPassword = ref('')
const newPassword = ref('')
const confirmPassword = ref('')
const error = ref('')
const roleLabels = { ADMIN: '管理员', COMMANDER: '指挥员', FIELD: '现场队员' }

async function loadProfile() {
  loading.value = true
  try { profile.value = await request('/auth/me') }
  catch (cause) { error.value = cause.message || '账号资料加载失败' }
  finally { loading.value = false }
}

async function changePassword() {
  error.value = ''
  if (!currentPassword.value) { error.value = '请输入当前密码'; return }
  if (newPassword.value.length < 8) { error.value = '新密码至少需要 8 位'; return }
  if (newPassword.value !== confirmPassword.value) { error.value = '两次输入的新密码不一致'; return }
  busy.value = true
  try {
    await request('/auth/change-password', 'POST', { currentPassword: currentPassword.value, newPassword: newPassword.value })
    clearSessionToken()
    uni.showToast({ title: '密码已修改，请重新登录', icon: 'success' })
    setTimeout(() => uni.reLaunch({ url: '/pages/login/login' }), 700)
  } catch (cause) { error.value = cause.message || '密码修改失败' }
  finally { busy.value = false }
}

onMounted(loadProfile)
</script>

<template>
  <view class="account-page">
    <view v-if="loading" class="state-card">正在读取账号资料…</view>
    <template v-else-if="profile">
      <view class="profile-card">
        <view class="avatar">{{ (profile.displayName || profile.username).slice(0, 1) }}</view>
        <view><text class="name">{{ profile.displayName || profile.username }}</text><text class="meta">{{ profile.username }} · {{ roleLabels[profile.role] || '现场队员' }}</text></view>
        <text class="status">正常</text>
      </view>

      <view v-if="profile.managedByEnvironment" class="notice-card">
        <text class="section-title">部署管理员</text>
        <text class="section-note">此账号由后端环境配置维护。修改密码时，请在后端设置 RESCUE_WEB_PASSWORD 并重启服务。</text>
      </view>

      <view v-else class="security-card">
        <text class="section-title">修改登录密码</text>
        <text class="section-note">修改后，网页与 App 上该账号的现有登录都会退出。</text>
        <text class="label">当前密码</text><input v-model="currentPassword" class="field" password autocomplete="current-password" maxlength="128" placeholder="请输入当前密码">
        <text class="label">新密码</text><input v-model="newPassword" class="field" password autocomplete="new-password" maxlength="128" placeholder="至少 8 位">
        <text class="label">确认新密码</text><input v-model="confirmPassword" class="field" password autocomplete="new-password" maxlength="128" placeholder="再次输入新密码">
        <text v-if="error" class="error">{{ error }}</text>
        <button class="primary" :loading="busy" :disabled="busy" @click="changePassword">{{ busy ? '正在修改…' : '修改并重新登录' }}</button>
      </view>
    </template>
    <view v-else class="state-card"><text>{{ error || '无法读取账号资料' }}</text><button @click="loadProfile">重新加载</button></view>
  </view>
</template>

<style>
.account-page{min-height:100vh;box-sizing:border-box;padding:28rpx;background:#f4f6f8;color:#172033}.profile-card,.security-card,.notice-card,.state-card{border:1rpx solid #e0e7ef;border-radius:24rpx;background:#fff;box-shadow:0 8rpx 24rpx rgba(31,57,89,.05)}.profile-card{display:flex;align-items:center;gap:18rpx;padding:24rpx}.avatar{display:flex;width:76rpx;height:76rpx;flex:0 0 76rpx;align-items:center;justify-content:center;border-radius:22rpx;color:#2457e6;background:linear-gradient(145deg,#e7efff,#e9f8f8);font-size:30rpx;font-weight:800}.profile-card>view:nth-child(2){display:flex;min-width:0;flex:1;flex-direction:column;gap:6rpx}.name{font-size:29rpx;font-weight:750}.meta{color:#667085;font-size:20rpx}.status{padding:7rpx 12rpx;border-radius:99rpx;color:#178c61;background:#eaf8f2;font-size:18rpx;font-weight:650}.security-card,.notice-card{display:flex;flex-direction:column;gap:14rpx;margin-top:18rpx;padding:26rpx}.section-title{font-size:28rpx;font-weight:750}.section-note{margin-bottom:8rpx;color:#667085;font-size:20rpx;line-height:1.55}.label{color:#475467;font-size:21rpx;font-weight:650}.field{height:88rpx;box-sizing:border-box;padding:0 20rpx;border:1rpx solid #d8e2ec;border-radius:14rpx;color:#172033;background:#f8fafc;font-size:27rpx}.error{padding:11rpx 13rpx;border-radius:10rpx;color:#b42330;background:#fff1f3;font-size:21rpx;line-height:1.5}.primary{min-height:88rpx;margin-top:8rpx;border:0;border-radius:14rpx;color:#fff;background:linear-gradient(105deg,#2f6fed,#319ac7);font-size:25rpx;font-weight:700}.primary[disabled]{opacity:.55}.state-card{display:flex;min-height:220rpx;align-items:center;justify-content:center;flex-direction:column;gap:18rpx;padding:28rpx;color:#667085;font-size:22rpx}.state-card button{min-height:72rpx;padding:0 24rpx;border-radius:13rpx;color:#2457e6;background:#eaf0ff;font-size:22rpx}
</style>
