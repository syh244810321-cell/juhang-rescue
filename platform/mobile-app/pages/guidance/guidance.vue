<script setup>
import { computed, onMounted, onUnmounted, ref } from 'vue'
import { request } from '../../utils/request.js'

const messages = ref([])
const devices = ref([])
const draft = ref({ deviceId: '', content: '' })
const sending = ref(false)
let timer
const deviceOptions = computed(() => [...new Set(devices.value.map(item => item.deviceId))])
const feed = computed(() => [...messages.value].reverse())
const templates = ['请报告当前位置与身体状态', '保持原地等待支援，注意安全', '确认收到后回复或按 SOS', '开启警示灯并保持通讯']
function delivery(value) { return ({ QUEUED: '队列中', PUBLISHED: '已下发', PLAYED: '设备已播报', FAILED: '发送失败' })[value] || value || '处理中' }
function time(value) { return value ? new Date(value).toLocaleString([], { hour: '2-digit', minute: '2-digit' }) : '' }
async function refresh() { try { const [list, latest] = await Promise.all([request('/guidance'), request('/devices/latest')]); messages.value = list; devices.value = latest; if (!deviceOptions.value.includes(draft.value.deviceId)) draft.value.deviceId = deviceOptions.value[0] || '' } catch (e) {} }
function useTemplate(value) { draft.value.content = value }
async function send() { if (!draft.value.deviceId) return uni.showToast({ title: '请选择目标设备', icon: 'none' }); if (!draft.value.content.trim()) return uni.showToast({ title: '请输入指导内容', icon: 'none' }); sending.value = true; try { await request('/guidance', 'POST', draft.value); draft.value.content = ''; await refresh(); uni.showToast({ title: '指导已发送', icon: 'success' }) } catch (e) {} finally { sending.value = false } }
onMounted(() => { refresh(); timer = setInterval(refresh, 5000) })
onUnmounted(() => clearInterval(timer))
</script>

<template>
  <view class="page"><view class="titlebar"><image class="header-icon" src="/static/icons/pulse.svg"/><view><text class="eyebrow">TEAM LINK</text><view class="title">协同通讯</view><text class="sub">下发的文字可由头盔端播报，并保留送达状态</text></view></view>
    <view class="compose"><picker :range="deviceOptions" @change="event => draft.deviceId = deviceOptions[event.detail.value]"><view class="picker">目标设备：{{ draft.deviceId || '请选择' }}</view></picker><view class="templates"><text v-for="item in templates" :key="item" @click="useTemplate(item)">{{ item }}</text></view><textarea v-model="draft.content" maxlength="200" placeholder="输入明确、可执行的现场指导…"/><button :loading="sending" @click="send">发送指导</button></view>
    <view class="section"><text>通讯记录</text><text>{{ messages.length }} 条</text></view><view v-for="message in feed" :key="message.id" class="message"><view class="message-head"><text>{{ message.deviceId }}</text><text :class="{ failed: message.deliveryStatus === 'FAILED' }">{{ delivery(message.deliveryStatus) }}</text></view><text class="content">{{ message.content }}</text><text class="time">{{ time(message.createdAt) }}</text></view><view v-if="!feed.length" class="empty">暂无现场指导记录</view>
  </view>
</template>

<style>
.page{min-height:100vh;background:#070d18;color:#f3f8ff;padding:24rpx}.titlebar{display:flex;align-items:center;gap:14rpx;margin:8rpx 0 24rpx}.header-icon{width:48rpx;height:48rpx}.titlebar view{flex:1}.eyebrow{display:block;color:#84cfff;font-size:18rpx;font-weight:750;letter-spacing:2rpx}.title{font-size:44rpx;font-weight:800;line-height:1.3;margin:4rpx 0}.sub{font-size:20rpx;color:#8398ae}.compose,.message{background:#101b2b;border:1rpx solid #1d334b;box-shadow:none}.picker,.compose textarea{background:#0b1422;border-color:#263f58;color:#dcecff}.templates text{background:#172f45;color:#a2d9f8}.compose button{background:#2876a9}.section{color:#f3f8ff}.section text:last-child,.time{color:#8197ac}.message-head{color:#8bd4ff}.message-head text:last-child{background:#153d31;color:#8ce6bf}.message-head .failed{background:#491d2a;color:#ffadb5}.content{color:#d2deea}.empty{color:#9bb0c4}
</style>
