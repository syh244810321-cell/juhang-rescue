<script setup>
import { computed, onMounted, onUnmounted, ref } from 'vue'
import { API_BASE } from '../../common/config.js'
import { request as api } from '../../utils/request.js'

const cameras = ref([]), snapshots = ref([]), events = ref([]), selectedCameraId = ref(''), busy = ref(false), state = ref(''), preview = ref(null)
let timer
const selectedCamera = computed(() => cameras.value.find(camera => camera.cameraId === selectedCameraId.value) || null)
function imageUrl(snapshot) { return `${API_BASE.replace(/\/api$/, '')}${snapshot.imageUrl}` }
function formatTime(value) { return value ? new Date(value).toLocaleString() : '' }
function detection(snapshot) { return events.value.find(event => event.type === 'VISION' && (String(event.snapshotId) === String(snapshot.id) || event.externalEventId === snapshot.eventId)) }
function detectionLabel(event) { return ({ person: '疑似人员', cat: '疑似猫', dog: '疑似狗' }[event?.detectedClass]) || '视觉识别' }
function reviewLabel(event) { return ({ PENDING: '待确认', CONFIRMED: '已确认', FALSE_POSITIVE: '误报' }[event?.aiReviewDecision]) || '' }
async function refresh() {
  try {
    const [cameraList, recentEvents] = await Promise.all([api('/cameras'), api('/events')])
    cameras.value = cameraList; events.value = recentEvents
    if (!cameras.value.some(camera => camera.cameraId === selectedCameraId.value)) selectedCameraId.value = cameras.value[0]?.cameraId || ''
    snapshots.value = selectedCamera.value ? await api(`/cameras/helmets/${selectedCamera.value.helmetId}/snapshots`) : []
  } catch (e) { snapshots.value = [] }
}
async function capturePhoto() {
  if (!selectedCamera.value) { state.value = '暂无已配置摄像头'; return }
  busy.value = true; state.value = `正在向 ${selectedCamera.value.cameraId} 下达拍照任务…`
  try { const task = await api(`/cameras/${selectedCamera.value.cameraId}/capture`, 'POST', { reason: 'mobile_camera_page' }); for (let i = 0; i < 18; i += 1) { await new Promise(resolve => setTimeout(resolve, 1000)); const result = await api(`/cameras/capture-tasks/${task.requestId}`); state.value = `拍照任务：${result.status}`; if (result.status !== 'PENDING') { await refresh(); return } } } catch (e) { state.value = '拍照下发失败，请检查摄像头网络' } finally { busy.value = false }
}
async function remove(snapshot) { uni.showModal({ title: '删除快照', content: '确认删除这张照片？', success: async result => { if (!result.confirm || !snapshot.cameraId) return; try { await api(`/cameras/${snapshot.cameraId}/snapshots/${snapshot.id}`, 'DELETE'); snapshots.value = snapshots.value.filter(item => item.id !== snapshot.id); uni.showToast({ title: '已删除', icon: 'success' }) } catch (e) {} } }) }
function changeCamera(event) { selectedCameraId.value = cameras.value[event.detail.value]?.cameraId || ''; refresh() }
onMounted(() => { refresh(); timer = setInterval(refresh, 10000) })
onUnmounted(() => clearInterval(timer))
</script>

<template>
  <view class="screen camera-screen">
    <view class="screen-head"><view><text class="screen-title">现场影像</text><view class="screen-subtitle"><text class="status-dot"></text><text>{{ selectedCamera ? `已连接 ${selectedCamera.cameraId} · 关联 ${selectedCamera.helmetId}` : '配置摄像头后即可抓拍取证' }}</text></view></view><button class="icon-button" aria-label="刷新影像" @click="refresh"><image src="/static/icons/refresh.svg" /></button></view>
    <view class="surface camera-control"><view class="control-head"><view><strong>现场取证</strong><text>抓拍任务会下发到对应头盔摄像头</text></view><image src="/static/icons/camera.svg"/></view><text class="field-label">选择摄像头</text><picker :range="cameras.map(camera => `${camera.cameraId} · ${camera.helmetId}`)" @change="changeCamera"><view class="picker"><image src="/static/icons/camera.svg"/><text>{{ selectedCamera ? `${selectedCamera.cameraId} · ${selectedCamera.helmetId}` : '暂无摄像头' }}</text><text>⌄</text></view></picker><button :loading="busy" :disabled="!selectedCamera || busy" class="primary-button capture-button" @click="capturePhoto"><image src="/static/icons/camera.svg"/>手动拍照</button><text v-if="state" class="state">{{ state }}</text></view>
    <view class="section-heading"><text>现场快照</text><text>{{ snapshots.length }} 张 · 点击查看大图</text></view>
    <view v-if="snapshots.length" class="snapshot-grid"><view v-for="snapshot in snapshots" :key="snapshot.id" class="surface snapshot-card"><image :src="imageUrl(snapshot)" mode="aspectFill" class="thumb" @click="preview = snapshot"/><view v-if="detection(snapshot)" class="detection-badge"><text>{{ detectionLabel(detection(snapshot)) }}</text><text>{{ Number.isFinite(detection(snapshot).confidence) ? Math.round(detection(snapshot).confidence*100)+'%' : '--' }} · {{ reviewLabel(detection(snapshot)) }}</text></view><view class="meta"><text>{{ formatTime(snapshot.capturedAt) }}</text><button class="delete-button" @click="remove(snapshot)">删除</button></view></view></view>
    <view v-else class="surface empty-panel"><image src="/static/icons/camera.svg"/><strong>{{ selectedCamera ? '尚无现场照片' : '暂无已配置摄像头' }}</strong><text>{{ selectedCamera ? '点击“手动拍照”获取第一张现场快照。' : '请先在设备配网中完成摄像头与头盔的对应关系。' }}</text></view>
    <view v-if="preview" class="overlay" @click="preview = null"><image :src="imageUrl(preview)" mode="widthFix" class="big"/><text class="close">点击关闭</text></view>
  </view>
</template>

<style>
.camera-screen{padding-bottom:50rpx}.icon-button{display:flex;width:76rpx;height:76rpx;align-items:center;justify-content:center;padding:0;border-radius:24rpx;background:#101b2d}.icon-button image{width:38rpx;height:38rpx}.camera-control{padding:24rpx}.control-head{display:flex;align-items:flex-start;justify-content:space-between;gap:16rpx}.control-head>view{display:flex;flex-direction:column;gap:6rpx}.control-head strong{color:#172033;font-size:28rpx}.control-head text{color:#8a94a6;font-size:19rpx}.control-head>image{width:45rpx;height:45rpx;padding:8rpx;border-radius:15rpx;background:#eaf0ff}.field-label{display:block;margin:21rpx 0 9rpx;color:#344054;font-size:21rpx;font-weight:620}.picker{display:flex;min-height:80rpx;align-items:center;justify-content:space-between;gap:9rpx;padding:0 17rpx;border:1rpx solid #dbe2ea;border-radius:16rpx;color:#344054;background:#f7f9fb;font-size:22rpx}.picker image{width:30rpx;height:30rpx}.picker text:nth-child(2){overflow:hidden;flex:1;text-overflow:ellipsis;white-space:nowrap}.picker text:last-child{color:#8a94a6}.capture-button{display:flex;width:100%;min-height:82rpx;align-items:center;justify-content:center;gap:8rpx;margin-top:20rpx}.capture-button image{width:31rpx;height:31rpx;filter:brightness(0) invert(1)}.state{display:block;margin-top:14rpx;color:#667085;font-size:19rpx}.snapshot-grid{display:grid;grid-template-columns:1fr 1fr;gap:14rpx}.snapshot-card{overflow:hidden}.thumb{display:block;width:100%;height:230rpx;background:#eaf1fb}.detection-badge{display:flex;align-items:center;justify-content:space-between;gap:7rpx;padding:9rpx 12rpx;color:#9a5b0b;background:#fff5e8;font-size:17rpx}.detection-badge text:first-child{font-weight:650}.detection-badge text:last-child{overflow:hidden;text-overflow:ellipsis;white-space:nowrap}.meta{display:flex;align-items:center;justify-content:space-between;gap:8rpx;padding:11rpx 13rpx}.meta text{overflow:hidden;color:#667085;font-size:17rpx;text-overflow:ellipsis;white-space:nowrap}.delete-button{min-height:54rpx;padding:0 12rpx;border-radius:10rpx;color:#b4232c;background:#fff0f1;font-size:18rpx}.overlay{position:fixed;inset:0;z-index:99;display:flex;align-items:center;justify-content:center;flex-direction:column;background:rgba(9,17,31,.92)}.big{width:92%;max-height:80vh;border-radius:16rpx}.close{margin-top:16rpx;color:#e9f2ff;font-size:22rpx}
</style>
