<script setup>
import { computed, onMounted, onUnmounted, ref } from 'vue'
import { request } from '../../utils/request.js'

const tasks = ref([])
const devices = ref([])
const formOpen = ref(false)
const sending = ref(false)
const draft = ref({ title: '', details: '', priority: 'HIGH', assignedDeviceId: '' })
let timer
const deviceOptions = computed(() => [...new Set(devices.value.map(item => item.deviceId))])
const activeTasks = computed(() => tasks.value.filter(item => item.status !== 'DONE' && item.status !== 'CANCELLED'))
const doneTasks = computed(() => tasks.value.filter(item => item.status === 'DONE'))
function taskStatus(value) { return ({ PENDING: '待执行', IN_PROGRESS: '执行中', DONE: '已完成', CANCELLED: '已取消' })[value] || value }
function deliveryStatus(value) { return ({ PENDING: '等待送达', SENT: '已下发', ACKED: '设备已确认', TIMEOUT: '送达超时', FAILED: '下发失败' })[value] || value || '等待送达' }
function time(value) { return value ? new Date(value).toLocaleString([], { month: 'numeric', day: 'numeric', hour: '2-digit', minute: '2-digit' }) : '' }
async function refresh() { try { const [list, latest] = await Promise.all([request('/dispatches'), request('/devices/latest')]); tasks.value = list; devices.value = latest; if (!deviceOptions.value.includes(draft.value.assignedDeviceId)) draft.value.assignedDeviceId = deviceOptions.value[0] || '' } catch (e) {} }
async function createTask() { if (!draft.value.assignedDeviceId) return uni.showToast({ title: '请先选择执行设备', icon: 'none' }); if (!draft.value.title.trim()) return uni.showToast({ title: '请填写任务标题', icon: 'none' }); sending.value = true; try { await request('/dispatches', 'POST', draft.value); draft.value.title = ''; draft.value.details = ''; formOpen.value = false; await refresh(); uni.showToast({ title: '任务已下发', icon: 'success' }) } catch (e) {} finally { sending.value = false } }
async function advance(task) { const status = task.status === 'PENDING' ? 'IN_PROGRESS' : 'DONE'; try { await request(`/dispatches/${task.id}/status`, 'PATCH', { status }); await refresh(); uni.showToast({ title: status === 'DONE' ? '任务已完成' : '已标记为执行中', icon: 'success' }) } catch (e) {} }
onMounted(() => { refresh(); timer = setInterval(refresh, 5000) })
onUnmounted(() => clearInterval(timer))
</script>

<template>
  <view class="page"><view class="titlebar"><image class="header-icon" src="/static/icons/task.svg"/><view><text class="eyebrow">OPERATIONS</text><view class="title">行动任务</view><text class="sub">将动作下发给设备，并保留送达回执</text></view><button class="add" @click="formOpen = !formOpen">{{ formOpen ? '收起' : '新任务' }}</button></view>
    <view v-if="formOpen" class="form"><text class="form-title">创建现场任务</text><input v-model="draft.title" maxlength="100" placeholder="例如：前往 A 区确认声源"/><textarea v-model="draft.details" maxlength="500" placeholder="补充任务目的、注意事项或联络方式（可选）"/><picker :range="deviceOptions" @change="event => draft.assignedDeviceId = deviceOptions[event.detail.value]"><view class="picker">执行设备：{{ draft.assignedDeviceId || '请选择' }}</view></picker><view class="priority"><text v-for="level in ['CRITICAL','HIGH','NORMAL','LOW']" :key="level" :class="{ selected: draft.priority === level }" @click="draft.priority = level">{{ level }}</text></view><button class="submit" :loading="sending" @click="createTask">创建并下发</button></view>
    <view class="summary"><view><strong>{{ activeTasks.length }}</strong><text>进行中的行动</text></view><view><strong>{{ doneTasks.length }}</strong><text>已完成记录</text></view><view><strong>{{ deviceOptions.length }}</strong><text>可调度设备</text></view></view>
    <view class="section"><text>当前行动</text><text>{{ activeTasks.length }} 项</text></view><view v-for="task in activeTasks" :key="task.id" class="task"><view class="task-head"><view><text class="task-title">{{ task.title }}</text><text class="task-device">{{ task.assignedDeviceId || '未分配设备' }}</text></view><text class="pill" :class="task.status === 'IN_PROGRESS' ? 'working' : ''">{{ taskStatus(task.status) }}</text></view><text v-if="task.details" class="details">{{ task.details }}</text><view class="task-footer"><text>{{ deliveryStatus(task.deliveryStatus) }} · {{ time(task.createdAt) }}</text><button @click="advance(task)">{{ task.status === 'PENDING' ? '开始执行' : '完成任务' }}</button></view></view><view v-if="!activeTasks.length" class="empty">没有正在执行的任务</view>
    <view v-if="doneTasks.length" class="section history"><text>已完成</text><text>保存在行动记录中</text></view><view v-for="task in doneTasks.slice(0, 8)" :key="task.id" class="done"><text>{{ task.title }}</text><text>{{ task.assignedDeviceId }} · {{ time(task.createdAt) }}</text></view>
  </view>
</template>

<style>
.page{min-height:100vh;background:#070d18;color:#f3f8ff;padding:24rpx}.titlebar{display:flex;justify-content:space-between;align-items:center;gap:14rpx;margin:8rpx 0 24rpx}.header-icon{width:48rpx;height:48rpx}.titlebar view{flex:1}.eyebrow{color:#84cfff}.sub,.section text:last-child{color:#8398ae}.add,.submit{background:#2876a9}.form,.task,.summary view{background:#101b2b;border:1rpx solid #1d334b;box-shadow:none}.form input,.form textarea,.picker{background:#0b1422;border-color:#263f58;color:#dcecff}.priority text{background:#17273a;color:#9bb0c4}.priority .selected{background:#1b527a;color:#fff;outline-color:#73d2ff}.summary strong,.section,.task-title{color:#f3f8ff}.summary view,.task-device,.details,.task-footer{color:#8da3ba}.task{border-radius:18rpx}.pill{background:#1d3449;color:#abd2eb}.pill.working{background:#1b527a;color:#dff3ff}.task-footer{border-top-color:#21384f}.task-footer button{background:#1c4f75;color:#dff3ff}.done{background:#17273a;color:#c3d2df}.done text:last-child{color:#8197ac}
</style>
