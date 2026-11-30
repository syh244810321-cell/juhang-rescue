<script setup>
import { onLoad } from '@dcloudio/uni-app'
import { ref, computed } from 'vue'
import { request } from '../../utils/request.js'
import { getCurrentUsername } from '../../utils/auth.js'

const tab = ref('create')
const roomId = ref('')
const maxParticipants = ref(0)
const accounts = ref([])
const selectedAccounts = ref([])
const accountQuery = ref('')
const accountState = ref('正在读取已注册账号…')
const requireApproval = ref(false)
const startWithMic = ref(true)
const startWithCamera = ref(false)

const capacityOptions = [
  { value: 0, label: '不限' },
  { value: 2, label: '2 人' },
  { value: 4, label: '4 人' },
  { value: 6, label: '6 人' },
  { value: 8, label: '8 人' },
  { value: 12, label: '12 人' },
  { value: 20, label: '20 人' }
]
const capacityLabels = capacityOptions.map(o => o.label)
const currentCapacityLabel = computed(() => capacityOptions.find(o => o.value === maxParticipants.value)?.label || '不限')

const myName = computed(() => (getCurrentUsername() || '').trim().toLowerCase())
const invitedUsers = computed(() => selectedAccounts.value.slice(0, 20))
const filteredAccounts = computed(() => {
  const q = accountQuery.value.trim().toLowerCase()
  const me = myName.value
  return accounts.value
    .filter(acc => (!me || acc.username.toLowerCase() !== me) && acc.username.toLowerCase().includes(q))
    .slice(0, 30)
})

async function loadAccounts() {
  try {
    const list = await request('/auth/accounts')
    const me = myName.value
    // 后端现在返回 {username, online} 对象数组；兼容旧版字符串数组
    accounts.value = Array.isArray(list)
      ? list.map(item => typeof item === 'string'
          ? { username: item, online: false }
          : { username: (item.username || '').toString(), online: Boolean(item.online) })
      : []
    selectedAccounts.value = selectedAccounts.value.filter(name => !me || name.trim().toLowerCase() !== me)
    const others = accounts.value.filter(acc => !me || acc.username.trim().toLowerCase() !== me).length
    accountState.value = `已读取 ${accounts.value.length} 个账号（可邀请 ${others} 个）`
  } catch {
    accountState.value = '账号列表暂不可用，请检查后端连接'
  }
}

function toggleAccount(name) {
  if (myName.value && name.trim().toLowerCase() === myName.value) return
  selectedAccounts.value = selectedAccounts.value.includes(name)
    ? selectedAccounts.value.filter(item => item !== name)
    : [...selectedAccounts.value, name].slice(0, 20)
}

function onCapacityChange(e) {
  maxParticipants.value = capacityOptions[e.detail.value].value
}

function enterRoom() {
  const id = roomId.value.trim().replace(/[^A-Za-z0-9_-]/g, '').slice(0, 64)
  if (!id) {
    uni.showToast({ title: '请输入房间号', icon: 'none' })
    return
  }
  const isCreate = tab.value === 'create'
  const max = isCreate ? maxParticipants.value : 0
  const invited = isCreate ? invitedUsers.value : []
  const approval = isCreate ? requireApproval.value : false
  const mic = isCreate ? startWithMic.value : true
  const cam = isCreate ? startWithCamera.value : false
  uni.navigateTo({
    url: `/pages/live-room/live-room?roomId=${encodeURIComponent(id)}&callType=WEB_APP&maxParticipants=${max}&invitedUsers=${encodeURIComponent(invited.join(','))}&requireApproval=${approval ? 1 : 0}&startWithMic=${mic ? 1 : 0}&startWithCamera=${cam ? 1 : 0}`
  })
}

onLoad(async (options = {}) => {
  roomId.value = String(options.roomId || '').replace(/[^A-Za-z0-9_-]/g, '').slice(0, 64)
  tab.value = options.tab === 'join' ? 'join' : 'create'
  await loadAccounts()
})
</script>

<template>
  <view class="setup-page">
    <view class="page-head">
      <view>
        <text class="eyebrow">LIVEKIT · MEETING</text>
        <text class="title">音视频会议</text>
        <text class="subtitle">网页、App、现场设备可同时加入同一房间。</text>
      </view>
      <view class="online"><i></i>账号链路在线</view>
    </view>

    <view class="tab-bar">
      <view :class="['tab', { active: tab === 'create' }]" @click="tab = 'create'"><text>自主创建会议</text></view>
      <view :class="['tab', { active: tab === 'join' }]" @click="tab = 'join'"><text>加入他人会议</text></view>
    </view>

    <view v-if="tab === 'create'" class="surface">
      <text class="section-title">创建会议</text>
      <text class="section-note">设置房间号、人数上限并邀请账号，确认后进入房间。</text>

      <text class="field-label">房间号</text>
      <input v-model="roomId" class="field" maxlength="64" placeholder="请输入房间号"/>
      <text class="field-hint">网页和 App 使用相同房间号</text>

      <text class="field-label">人数上限</text>
      <picker :range="capacityLabels" @change="onCapacityChange">
        <view class="field picker-field">{{ currentCapacityLabel }} <text>⌄</text></view>
      </picker>

      <text class="section-title second">邀请账号</text>
      <text class="section-note">选择需要通知的账号；开启限制后，未受邀账号无法入会。</text>
      <input v-model="accountQuery" class="field" placeholder="搜索账号"/>
      <text class="field-hint">{{ accountState }}</text>
      <view class="account-list">
        <button v-for="acc in filteredAccounts" :key="acc.username" :class="['account-chip', { selected: selectedAccounts.includes(acc.username) }]" @click="toggleAccount(acc.username)">
          <text>{{ selectedAccounts.includes(acc.username) ? '✓' : '+' }}</text>{{ acc.username }}
        </button>
        <text v-if="!filteredAccounts.length" class="account-empty">没有符合条件的账号</text>
      </view>
      <text class="field-hint">已选择 {{ invitedUsers.length }} 个账号</text>
      <view class="check-row"><checkbox :checked="requireApproval" color="#22d3ee" @click="requireApproval = !requireApproval"/><text>仅允许受邀账号入会</text></view>

      <text class="section-title second">入会时设备状态</text>
      <text class="section-note">进入房间后仍可随时切换</text>
      <view class="switch-row">
        <view><text>麦克风</text><small>{{ startWithMic ? '默认打开' : '默认关闭' }}</small></view>
        <switch :checked="startWithMic" color="#22d3ee" @change="event => startWithMic = event.detail.value"/>
      </view>
      <view class="switch-row">
        <view><text>摄像头</text><small>{{ startWithCamera ? '默认打开' : '默认关闭' }}</small></view>
        <switch :checked="startWithCamera" color="#22d3ee" @change="event => startWithCamera = event.detail.value"/>
      </view>

      <button class="enter-button" @click="enterRoom">创建并进入会议 <text>→</text></button>
    </view>

    <view v-else class="surface join-card">
      <text class="section-title">加入会议</text>
      <text class="section-note">输入他人分享给你的房间号，即可进入同一会议。</text>
      <text class="field-label">房间号</text>
      <input v-model="roomId" class="field" maxlength="64" placeholder="输入房间号"/>
      <button class="enter-button" @click="enterRoom">加入会议 <text>→</text></button>
    </view>

    <text class="safe-note">首次使用需允许系统访问摄像头和麦克风。请使用 HTTPS 映射或 App 的安全 WebView。</text>
  </view>
</template>

<style scoped>
.setup-page { min-height: 100vh; padding: 34rpx 28rpx 50rpx; background: linear-gradient(160deg, #020617 0%, #081426 48%, #0d1d36 100%); box-sizing: border-box; color: #e2e8f0; }
.page-head { display: flex; justify-content: space-between; gap: 15rpx; align-items: flex-start; margin-bottom: 28rpx; }
.eyebrow { display: block; color: #7dd3fc; font-size: 18rpx; font-weight: 800; letter-spacing: 3rpx; text-shadow: 0 0 10rpx rgba(125, 211, 252, 0.4); }
.title { display: block; margin-top: 8rpx; color: #ffffff; font-size: 42rpx; font-weight: 800; text-shadow: 0 0 20rpx rgba(125, 211, 252, 0.25); }
.subtitle { display: block; max-width: 560rpx; margin-top: 10rpx; color: #94a3b8; font-size: 21rpx; line-height: 1.5; }
.online { display: flex; align-items: center; gap: 8rpx; padding: 10rpx 14rpx; border-radius: 99rpx; background: rgba(15, 23, 42, 0.6); border: 1rpx solid rgba(125, 211, 252, 0.2); color: #7dd3fc; font-size: 19rpx; font-weight: 700; }
.online i { width: 12rpx; height: 12rpx; border-radius: 50%; background: #22d3ee; box-shadow: 0 0 8rpx rgba(34, 211, 238, 0.7); }
.tab-bar { display: flex; gap: 12rpx; margin-bottom: 22rpx; }
.tab { flex: 1; padding: 18rpx 0; text-align: center; border-radius: 16rpx; background: rgba(15, 23, 42, 0.55); border: 1rpx solid rgba(125, 211, 252, 0.15); color: #94a3b8; font-size: 24rpx; font-weight: 700; }
.tab.active { background: rgba(34, 211, 238, 0.12); border-color: rgba(34, 211, 238, 0.45); color: #22d3ee; box-shadow: 0 0 24rpx rgba(34, 211, 238, 0.15); }
.surface { margin-bottom: 18rpx; padding: 24rpx; border: 1rpx solid rgba(125, 211, 252, 0.2); border-radius: 22rpx; background: rgba(15, 23, 42, 0.7); box-shadow: 0 10rpx 30rpx rgba(0, 0, 0, 0.25); }
.section-title { display: block; color: #ffffff; font-size: 27rpx; font-weight: 800; }
.section-title.second { margin-top: 26rpx; }
.section-note { display: block; margin-top: 7rpx; color: #94a3b8; font-size: 18rpx; }
.field-label { display: block; margin: 20rpx 0 9rpx; color: #bae6fd; font-size: 22rpx; font-weight: 600; }
.field { width: 100%; min-height: 80rpx; box-sizing: border-box; padding: 0 18rpx; border: 1rpx solid rgba(125, 211, 252, 0.22); border-radius: 14rpx; background: rgba(2, 6, 23, 0.5); color: #f1f5f9; font-size: 24rpx; }
.field-hint { display: block; margin-top: 8rpx; color: #64748b; font-size: 18rpx; }
.picker-field { display: flex; align-items: center; justify-content: space-between; }
.picker-field text { color: #7dd3fc; font-size: 28rpx; }
.account-list { display: flex; flex-wrap: wrap; gap: 10rpx; min-height: 54rpx; margin: 13rpx 0; }
.account-chip { display: flex; align-items: center; gap: 7rpx; min-height: 54rpx; margin: 0; padding: 0 16rpx; border: 1rpx solid rgba(125, 211, 252, 0.2); border-radius: 12rpx; background: transparent; color: #e2e8f0; font-size: 19rpx; }
.account-chip::after { display: none; }
.account-chip.selected { border-color: #22d3ee; background: rgba(34, 211, 238, 0.12); color: #22d3ee; font-weight: 700; }
.account-chip text { color: #22d3ee; font-weight: 800; }
.account-empty { color: #64748b; font-size: 19rpx; line-height: 54rpx; }
.check-row { display: flex; align-items: center; gap: 10rpx; margin-top: 12rpx; color: #cbd5e1; font-size: 22rpx; }
.switch-row { display: flex; justify-content: space-between; align-items: center; padding: 16rpx 0; border-bottom: 1rpx solid rgba(125, 211, 252, 0.1); }
.switch-row view { display: flex; flex-direction: column; gap: 4rpx; }
.switch-row text { color: #e2e8f0; font-size: 24rpx; font-weight: 600; }
.switch-row small { color: #94a3b8; font-size: 18rpx; }
.enter-button { display: flex; align-items: center; justify-content: center; gap: 10rpx; margin-top: 28rpx; min-height: 88rpx; border: 0; border-radius: 14rpx; background: linear-gradient(100deg, #0ea5e9 0%, #22d3ee 100%); color: #020617; font-size: 30rpx; font-weight: 800; box-shadow: 0 12rpx 32rpx rgba(14, 165, 233, 0.35), 0 0 24rpx rgba(34, 211, 238, 0.15); }
.enter-button::after { border: 0; }
.enter-button text { font-size: 32rpx; }
.join-card { text-align: left; }
.safe-note { display: block; margin-top: 12rpx; color: #64748b; font-size: 18rpx; line-height: 1.5; text-align: center; }
</style>
