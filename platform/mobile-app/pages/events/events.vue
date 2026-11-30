<script setup>
import { computed, onMounted, onUnmounted, ref } from 'vue'
import { request } from '../../utils/request.js'

const events = ref([])
const devices = ref([])
const activeFilter = ref('OPEN')
const composerOpen = ref(false)
const saving = ref(false)
const draft = ref({ deviceId: '', severity: 'HIGH', summary: '' })
let timer

const deviceOptions = computed(() => [...new Set(devices.value.map(item => item.deviceId))])
const filtered = computed(() => events.value.filter(item => activeFilter.value === 'ALL' || item.status === activeFilter.value).sort((a, b) => new Date(b.occurredAt) - new Date(a.occurredAt)))
const counts = computed(() => ({ OPEN: events.value.filter(item => item.status === 'OPEN').length, ACKNOWLEDGED: events.value.filter(item => item.status === 'ACKNOWLEDGED').length }))

function statusText(value) { return ({ OPEN: '待处置', ACKNOWLEDGED: '处理中', RESOLVED: '已办结' })[value] || value }
function typeText(value) { return ({ SOS: 'SOS 求援', VISION: '视觉识别', GEOFENCE: '电子围栏', MANUAL_REPORT: '人工上报', FALL: '疑似跌倒' })[value] || '现场事件' }
function formatTime(value) { return value ? new Date(value).toLocaleString([], { month: 'numeric', day: 'numeric', hour: '2-digit', minute: '2-digit' }) : '未知时间' }

async function refresh() {
  try {
    const [list, latest] = await Promise.all([request('/events'), request('/devices/latest')])
    events.value = list
    devices.value = latest
    if (!deviceOptions.value.includes(draft.value.deviceId)) draft.value.deviceId = deviceOptions.value[0] || ''
  } catch (e) {}
}
async function updateStatus(id, status) { try { await request(`/events/${id}/status`, 'PATCH', { status }); await refresh(); uni.showToast({ title: status === 'ACKNOWLEDGED' ? '已接手处置' : '事件已办结', icon: 'success' }) } catch (e) {} }
async function createEvent() {
  if (!draft.value.deviceId) return uni.showToast({ title: '请选择关联设备', icon: 'none' })
  if (!draft.value.summary.trim()) return uni.showToast({ title: '请填写事件说明', icon: 'none' })
  const device = devices.value.find(item => item.deviceId === draft.value.deviceId) || {}
  saving.value = true
  try { await request('/events', 'POST', { ...draft.value, type: 'MANUAL_REPORT', latitude: device.latitude ?? 0, longitude: device.longitude ?? 0 }); draft.value.summary = ''; composerOpen.value = false; await refresh(); uni.showToast({ title: '事件已建卡', icon: 'success' }) } catch (e) {} finally { saving.value = false }
}

onMounted(() => { refresh(); timer = setInterval(refresh, 5000) })
onUnmounted(() => clearInterval(timer))
</script>

<template>
  <view class="page">
    <view class="titlebar"><image class="header-icon" src="/static/icons/alert.svg"/><view><text class="eyebrow">INCIDENT DESK</text><view class="title">处置中心</view><text class="sub">事件留痕、状态流转均写入平台数据库</text></view><button class="add" @click="composerOpen = !composerOpen">{{ composerOpen ? '收起' : '上报' }}</button></view>
    <view v-if="composerOpen" class="composer"><text class="composer-title">人工创建事件</text><picker :range="deviceOptions" @change="event => draft.deviceId = deviceOptions[event.detail.value]"><view class="picker">关联设备：{{ draft.deviceId || '请选择' }}</view></picker><view class="severity"><text v-for="level in ['CRITICAL','HIGH','NORMAL']" :key="level" :class="{ selected: draft.severity === level }" @click="draft.severity = level">{{ level }}</text></view><textarea v-model="draft.summary" maxlength="200" placeholder="简洁说明现场情况、位置或需要的支援…"/><button class="submit" :loading="saving" @click="createEvent">提交事件卡</button></view>
    <view class="filters"><view v-for="item in [{id:'OPEN',label:'待处置',count:counts.OPEN},{id:'ACKNOWLEDGED',label:'处理中',count:counts.ACKNOWLEDGED},{id:'ALL',label:'全部'}]" :key="item.id" :class="{ chosen: activeFilter === item.id }" @click="activeFilter = item.id">{{ item.label }}<text v-if="item.count !== undefined"> {{ item.count }}</text></view></view>
    <view v-for="event in filtered" :key="event.id" class="event-card" :class="`severity-${event.severity || 'NORMAL'}`"><view class="event-head"><view><text class="event-type">{{ typeText(event.type) }}</text><text class="event-device">{{ event.deviceId }}</text></view><text class="status" :class="`status-${event.status}`">{{ statusText(event.status) }}</text></view><text class="event-summary">{{ event.summary || '设备发出紧急告警，请核实现场情况。' }}</text><view class="event-meta"><text>{{ formatTime(event.occurredAt) }}</text><text v-if="event.latitude || event.longitude">已关联定位</text></view><view v-if="event.status !== 'RESOLVED'" class="actions"><button v-if="event.status === 'OPEN'" @click="updateStatus(event.id, 'ACKNOWLEDGED')">接手处置</button><button class="resolve" @click="updateStatus(event.id, 'RESOLVED')">办结归档</button></view></view>
    <view v-if="!filtered.length" class="empty"><text>当前没有{{ activeFilter === 'OPEN' ? '待处置' : activeFilter === 'ACKNOWLEDGED' ? '处理中的' : '' }}事件</text><small>设备告警或人工上报会自动保存在这里。</small></view>
  </view>
</template>

<style>
.page{min-height:100vh;background:#070d18;color:#f3f8ff;padding:24rpx;box-sizing:border-box}.titlebar{display:flex;justify-content:space-between;align-items:center;gap:14rpx;margin:8rpx 0 24rpx}.header-icon{width:48rpx;height:48rpx}.titlebar view{flex:1}.eyebrow{display:block;color:#84cfff;font-size:18rpx;font-weight:750;letter-spacing:2rpx}.title{font-size:44rpx;font-weight:800;line-height:1.3;margin:4rpx 0}.sub{font-size:20rpx;color:#8398ae}.add{min-width:86rpx;min-height:66rpx;border-radius:12rpx;background:#20557d;color:#fff;font-size:22rpx}.composer{display:flex;flex-direction:column;gap:16rpx;background:#101b2b;border:1rpx solid #1d334b;border-radius:18rpx;padding:22rpx;margin-bottom:20rpx}.composer-title{font-size:28rpx;font-weight:750}.picker,.composer textarea{box-sizing:border-box;width:100%;background:#0b1422;border:1rpx solid #263f58;border-radius:11rpx;padding:16rpx;font-size:24rpx;color:#dcecff}.composer textarea{height:142rpx}.severity{display:flex;gap:10rpx}.severity text{flex:1;text-align:center;background:#17273a;border-radius:9rpx;padding:12rpx 4rpx;color:#9bb0c4;font-size:19rpx;font-weight:650}.severity .selected{background:#1b527a;color:#fff;outline:1rpx solid #73d2ff}.submit{background:#2876a9;color:#fff;border-radius:11rpx;font-size:25rpx}.filters{display:flex;gap:12rpx;overflow:hidden;margin:26rpx 0 18rpx}.filters view{white-space:nowrap;padding:12rpx 17rpx;border-radius:99rpx;background:#17273a;color:#9db2c5;font-size:22rpx}.filters .chosen{background:#e5f4ff;color:#092038}.event-card{background:#101b2b;border:1rpx solid #1d334b;border-radius:18rpx;padding:22rpx;margin-bottom:14rpx;border-left:6rpx solid #6196be}.severity-CRITICAL{border-left-color:#ff6e7a}.severity-HIGH{border-left-color:#ffb450}.event-head{display:flex;justify-content:space-between;gap:18rpx}.event-type{display:block;color:#f3f8ff;font-size:28rpx;font-weight:750}.event-device{display:block;margin-top:5rpx;color:#8aa1b8;font-size:20rpx}.status{align-self:flex-start;padding:6rpx 12rpx;border-radius:99rpx;font-size:19rpx}.status-OPEN{background:#491d2a;color:#ffadb5}.status-ACKNOWLEDGED{background:#49371e;color:#ffd187}.status-RESOLVED{background:#153d31;color:#8ce6bf}.event-summary{display:block;font-size:25rpx;line-height:1.55;margin:18rpx 0;color:#d2deea}.event-meta{display:flex;justify-content:space-between;color:#8299b0;font-size:20rpx}.actions{display:flex;gap:14rpx;margin-top:20rpx}.actions button{flex:1;min-height:64rpx;background:#1c4f75;color:#dff3ff;border-radius:10rpx;font-size:22rpx}.actions .resolve{background:#223448;color:#b9cadb}.empty{display:flex;flex-direction:column;gap:10rpx;align-items:center;padding:120rpx 20rpx;color:#9bb0c4;font-size:26rpx}.empty small{font-size:21rpx;color:#718aa1}
</style>
