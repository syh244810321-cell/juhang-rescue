<script setup>
import { computed, onMounted, onUnmounted, ref } from 'vue'
import { request as api } from '../../utils/request.js'
import { wgsToGcj } from '../../utils/geo.js'

const devices = ref([])
const presence = ref([])
const events = ref([])
const selectedDevice = ref('')
const trackHours = ref(6)
const trackPoints = ref([])
const trackMode = ref(false)
const commandState = ref({})
let refreshTimer

const trackHourOptions = [
  { label: '近 1 小时', value: 1 },
  { label: '近 3 小时', value: 3 },
  { label: '近 6 小时', value: 6 },
]

const presenceById = computed(() => Object.fromEntries(presence.value.map(item => [item.deviceId, item])))
const rows = computed(() => {
  const ids = new Set([...devices.value.map(d => d.deviceId), ...presence.value.map(p => p.deviceId)])
  return [...ids].map(id => {
    const d = devices.value.find(item => item.deviceId === id) || { deviceId: id }
    const lastSeenAt = presenceById.value[id]?.lastSeenAt
    const ageSeconds = lastSeenAt ? Math.max(0, Math.floor((Date.now() - new Date(lastSeenAt).getTime()) / 1000)) : null
    const online = presenceById.value[id]?.status === 'ONLINE'
    return { ...d, online, lastSeenAt, ageSeconds, stale: online && (ageSeconds == null || ageSeconds > 75), sos: events.value.some(e => e.deviceId === id && e.type === 'SOS' && e.status !== 'RESOLVED') }
  })
})
const trackMarkers = computed(() => {
  if (!trackPoints.value.length) return []
  const first = trackPoints.value[0]
  const last = trackPoints.value[trackPoints.value.length - 1]
  const start = wgsToGcj(first.longitude, first.latitude)
  const end = wgsToGcj(last.longitude, last.latitude)
  const markers = [
    { id: 1, latitude: start.lat, longitude: start.lng, title: `起点 · ${formatTrackTime(first.reportedAt)}`, callout: { content: '起点', display: 'BYCLICK' } },
    { id: 2, latitude: end.lat, longitude: end.lng, title: `终点 · ${formatTrackTime(last.reportedAt)}`, callout: { content: '终点', display: 'BYCLICK' } },
  ]
  const startMs = new Date(first.reportedAt).getTime()
  const endMs = new Date(last.reportedAt).getTime()
  events.value.filter(event => event.deviceId === selectedDevice.value && event.latitude != null && event.longitude != null &&
    (event.latitude !== 0 || event.longitude !== 0) && new Date(event.occurredAt).getTime() >= startMs && new Date(event.occurredAt).getTime() <= endMs)
    .forEach((event, index) => {
      const p = wgsToGcj(event.longitude, event.latitude)
      markers.push({ id: index + 3, latitude: p.lat, longitude: p.lng, title: `${eventTypeLabel(event.type)} · ${formatTrackTime(event.occurredAt)}`, callout: { content: eventTypeLabel(event.type), display: 'BYCLICK' } })
    })
  return markers
})
const trackPolyline = computed(() => ({
  points: trackPoints.value.map(p => wgsToGcj(p.longitude, p.latitude)),
  color: '#ffd166', width: 5
}))
const mapCenter = computed(() => {
  if (trackPoints.value.length) return wgsToGcj(trackPoints.value[trackPoints.value.length - 1].longitude, trackPoints.value[trackPoints.value.length - 1].latitude)
  return { lat: 28.0086, lng: 120.6753 }
})
const trackSummary = computed(() => summarizeTrack(trackPoints.value))
const onlineCount = computed(() => rows.value.filter(item => item.online && !item.stale).length)
const attentionCount = computed(() => rows.value.filter(item => item.sos || !item.online || item.stale).length)

async function refresh() {
  try {
    const [latest, online, allEvents] = await Promise.all([api('/devices/latest'), api('/devices/presence'), api('/events')])
    devices.value = latest; presence.value = online; events.value = allEvents
    if (!selectedDevice.value && rows.value.length) selectedDevice.value = rows.value[0].deviceId
  } catch (e) { /* toast */ }
}
async function loadTrack() {
  if (!selectedDevice.value) return
  trackMode.value = true
  try {
    trackPoints.value = await api(`/devices/${selectedDevice.value}/track?hours=${trackHours.value}`)
    uni.showToast({ title: `近 ${trackHours.value} 小时 · ${trackPoints.value.length} 点`, icon: 'none' })
  } catch (e) { trackPoints.value = [] }
}
async function command(deviceId, cmd) {
  commandState.value[deviceId] = '下发中'
  try {
    const created = await api('/commands', 'POST', { deviceId, command: cmd })
    for (let i = 0; i < 12; i++) {
      await new Promise(resolve => setTimeout(resolve, 1000))
      const result = await api(`/commands/${created.requestId}`)
      commandState.value[deviceId] = result.status
      if (result.status !== 'PENDING') return
    }
  } catch (e) { commandState.value[deviceId] = '失败' }
}

function selectTrackHours(event) {
  trackHours.value = trackHourOptions[event.detail.value].value
  trackPoints.value = []
}
function eventTypeLabel(type) { return ({ SOS: 'SOS 求救', VISION: '视觉识别', GEOFENCE: '围栏告警', MANUAL_REPORT: '人工事件' })[type] || '事件' }
function formatTrackTime(value) { return value ? new Date(value).toLocaleTimeString() : '--' }
function pointDistanceM(a, b) {
  const radians = Math.PI / 180
  const dLat = (b.latitude - a.latitude) * radians
  const dLon = (b.longitude - a.longitude) * radians
  const x = Math.sin(dLat / 2) ** 2 + Math.cos(a.latitude * radians) * Math.cos(b.latitude * radians) * Math.sin(dLon / 2) ** 2
  return 6371000 * 2 * Math.atan2(Math.sqrt(x), Math.sqrt(1 - x))
}
function summarizeTrack(points) {
  if (!points.length) return { count: 0, distanceM: 0, startAt: null, endAt: null, durationMin: 0 }
  let distanceM = 0
  for (let i = 1; i < points.length; i += 1) distanceM += pointDistanceM(points[i - 1], points[i])
  const startAt = points[0].reportedAt
  const endAt = points[points.length - 1].reportedAt
  return { count: points.length, distanceM, startAt, endAt, durationMin: Math.max(0, Math.round((new Date(endAt) - new Date(startAt)) / 60000)) }
}
function formatTrackDistance(distanceM) { return distanceM >= 1000 ? `${(distanceM / 1000).toFixed(2)} km` : `${Math.round(distanceM)} m` }
function formatAge(seconds) { if (!Number.isFinite(seconds)) return '未收到上报'; if (seconds < 60) return `${seconds} 秒前`; if (seconds < 3600) return `${Math.floor(seconds / 60)} 分钟前`; return `${Math.floor(seconds / 3600)} 小时前` }

onMounted(() => { refresh(); refreshTimer = setInterval(refresh, 3000) })
onUnmounted(() => clearInterval(refreshTimer))
</script>

<template>
  <view class="screen devices-screen">
    <view class="screen-head">
      <view><text class="screen-title">设备管理</text><view class="screen-subtitle"><text class="status-dot"></text><text>{{ onlineCount }}/{{ rows.length }} 台在线 · {{ attentionCount }} 台需要关注</text></view></view>
      <button class="icon-button" :loading="false" aria-label="刷新设备" @click="refresh"><image src="/static/icons/refresh.svg" /></button>
    </view>

    <view class="device-summary">
      <view class="surface summary-card"><image src="/static/icons/device.svg"/><text>已接入设备</text><strong class="numeric">{{ rows.length }}</strong></view>
      <view class="surface summary-card"><image src="/static/icons/shield.svg"/><text>正常在线</text><strong class="numeric success">{{ onlineCount }}</strong></view>
      <view class="surface summary-card"><image src="/static/icons/alert.svg"/><text>需要关注</text><strong class="numeric danger">{{ attentionCount }}</strong></view>
    </view>

    <view class="section-heading"><text>轨迹回放</text><text>{{ trackMode ? '已展开地图' : '选择设备查看移动轨迹' }}</text></view>
    <view class="surface track-controls">
      <picker :range="rows.map(d => d.deviceId)" @change="e => { selectedDevice = rows[e.detail.value].deviceId; trackPoints = [] }"><view class="picker"><image src="/static/icons/device.svg"/><text>{{ selectedDevice || '选择设备' }}</text><text>⌄</text></view></picker>
      <picker :range="trackHourOptions" range-key="label" @change="selectTrackHours"><view class="picker"><image src="/static/icons/clock.svg"/><text>{{ trackHourOptions.find(item => item.value === trackHours).label }}</text><text>⌄</text></view></picker>
      <button class="primary-button track-button" @click="loadTrack">加载轨迹</button>
    </view>
    <view v-if="trackMode" class="surface map-stage">
      <map v-if="trackPoints.length" class="map" :latitude="mapCenter.lat" :longitude="mapCenter.lng" :scale="14" :markers="trackMarkers" :polyline="[trackPolyline]" />
      <view v-else class="map-empty"><image src="/static/icons/route.svg"/><strong>该设备暂无轨迹点</strong><text>设备开始上报位置后，轨迹会显示在这里。</text></view>
      <view v-if="trackSummary.count" class="track-summary"><text>{{ formatTrackTime(trackSummary.startAt) }} → {{ formatTrackTime(trackSummary.endAt) }}</text><text>{{ trackSummary.count }} 点 · 约 {{ formatTrackDistance(trackSummary.distanceM) }} · {{ trackSummary.durationMin }} 分钟</text></view>
    </view>

    <view class="section-heading"><text>设备列表</text><text>每 3 秒同步一次</text></view>
    <view v-for="d in rows" :key="d.deviceId" class="surface device-card" :class="{ 'danger-card': d.sos || !d.online || d.stale }">
      <view class="device-card-head"><view class="device-name"><view class="device-icon"><image src="/static/icons/device.svg"/></view><view><strong>{{ d.deviceId }}</strong><text>最后上报 {{ formatAge(d.ageSeconds) }}</text></view></view><text :class="['status-pill', d.online && !d.stale ? 'online' : 'offline']">{{ d.online ? (d.stale ? '数据滞后' : '在线') : '离线' }}</text></view>
      <view class="vital-row"><view><text>心率</text><strong class="numeric">{{ d.heartRate ?? '--' }}<small>bpm</small></strong></view><view><text>血氧</text><strong class="numeric">{{ d.spo2 ?? '--' }}<small>%</small></strong></view><view><text>方向</text><strong class="numeric">{{ d.heading ?? '--' }}<small>°</small></strong></view></view>
      <view class="device-meta"><view class="device-meta-item"><image src="/static/icons/location.svg"/><text>{{ d.latitude != null && d.longitude != null ? `${d.latitude}, ${d.longitude}` : '暂无定位' }}</text></view><view v-if="d.sos" class="device-meta-item alert"><image src="/static/icons/alert.svg"/><text>SOS 待处理</text></view></view>
      <view class="buttons"><button :disabled="!d.online || d.stale" @click="command(d.deviceId, 'WARNING_LIGHT_ON')">警示灯开</button><button :disabled="!d.online || d.stale" @click="command(d.deviceId, 'WARNING_LIGHT_OFF')">警示灯关</button><button :disabled="!d.online || d.stale" @click="command(d.deviceId, 'HEADLAMP_ON')">头灯开</button><button :disabled="!d.online || d.stale" @click="command(d.deviceId, 'HEADLAMP_AUTO')">头灯自动</button></view>
      <text v-if="commandState[d.deviceId]" class="state">命令：{{ commandState[d.deviceId] }}</text>
    </view>
    <view v-if="!rows.length" class="surface empty-panel"><image src="/static/icons/empty.svg"/><strong>暂无接入设备</strong><text>设备上线并开始上报后，会自动出现在这里。</text></view>
  </view>
</template>

<style>
.devices-screen{padding-bottom:50rpx}.icon-button{display:flex;width:76rpx;height:76rpx;align-items:center;justify-content:center;padding:0;border-radius:24rpx;background:#101b2d}.icon-button image{width:38rpx;height:38rpx}.device-summary{display:grid;grid-template-columns:repeat(3,1fr);gap:12rpx}.summary-card{display:flex;min-height:154rpx;flex-direction:column;padding:18rpx}.summary-card image{width:32rpx;height:32rpx;margin-bottom:12rpx}.summary-card text{color:#667085;font-size:19rpx}.summary-card strong{margin-top:5rpx;color:#172033;font-size:31rpx}.summary-card .success{color:#178c61}.summary-card .danger{color:#d93843}.track-controls{display:grid;grid-template-columns:1fr 1fr;gap:12rpx;padding:18rpx}.track-controls picker{min-width:0}.picker{display:flex;min-height:76rpx;align-items:center;justify-content:space-between;gap:8rpx;padding:0 15rpx;border:1rpx solid #dbe2ea;border-radius:16rpx;color:#344054;background:#f7f9fb;font-size:20rpx}.picker image{width:28rpx;height:28rpx;flex:0 0 28rpx}.picker text:nth-child(2){overflow:hidden;flex:1;text-overflow:ellipsis;white-space:nowrap}.picker text:last-child{color:#8a94a6}.track-button{grid-column:1/-1;width:100%;min-height:76rpx;font-size:23rpx}.map-stage{position:relative;overflow:hidden;height:470rpx;margin-top:18rpx}.map{width:100%;height:100%}.map-empty{display:flex;height:100%;align-items:center;justify-content:center;flex-direction:column;padding:40rpx;text-align:center;background:linear-gradient(145deg,#eaf1fb,#f8fbff)}.map-empty image{width:72rpx;height:72rpx;margin-bottom:18rpx;padding:14rpx;border-radius:50%;background:#fff}.map-empty strong{color:#172033;font-size:27rpx}.map-empty text{margin-top:9rpx;color:#667085;font-size:20rpx}.track-summary{position:absolute;left:16rpx;right:16rpx;bottom:16rpx;display:flex;align-items:center;justify-content:space-between;gap:12rpx;padding:13rpx 16rpx;border:1rpx solid rgba(229,234,240,.92);border-radius:15rpx;background:rgba(255,255,255,.94);color:#667085;font-size:18rpx}.device-card{margin-bottom:16rpx;padding:22rpx}.danger-card{border-color:#ffd4d7}.device-card-head,.device-name,.device-meta,.buttons{display:flex;align-items:center}.device-card-head{justify-content:space-between;gap:14rpx}.device-name{min-width:0;gap:11rpx}.device-icon{display:flex;width:48rpx;height:48rpx;flex:0 0 48rpx;align-items:center;justify-content:center;border-radius:16rpx;background:#eaf0ff}.device-icon image{width:30rpx;height:30rpx}.device-name view:last-child{display:flex;min-width:0;flex-direction:column;gap:5rpx}.device-name strong{overflow:hidden;color:#172033;font-size:26rpx;text-overflow:ellipsis;white-space:nowrap}.device-name text{color:#8a94a6;font-size:18rpx}.status-pill{padding:7rpx 12rpx;border-radius:99rpx;font-size:18rpx}.status-pill.online{color:#178c61;background:#eaf8f2}.status-pill.offline{color:#b4232c;background:#fff0f1}.vital-row{display:grid;grid-template-columns:repeat(3,1fr);margin:20rpx 0 14rpx;padding:17rpx 0;border-top:1rpx solid #edf0f4;border-bottom:1rpx solid #edf0f4}.vital-row view{padding-left:16rpx;border-left:1rpx solid #edf0f4}.vital-row view:first-child{padding-left:0;border-left:0}.vital-row text{display:block;color:#8a94a6;font-size:18rpx}.vital-row strong{display:block;margin-top:6rpx;color:#172033;font-size:27rpx}.vital-row small{margin-left:3rpx;color:#8a94a6;font-size:15rpx}.device-meta{justify-content:space-between;gap:12rpx;color:#8a94a6;font-size:18rpx}.device-meta>text{display:flex;align-items:center;gap:5rpx}.device-meta image{width:23rpx;height:23rpx}.device-meta .alert{color:#b4232c}.buttons{gap:8rpx;margin-top:18rpx}.buttons button{flex:1;min-height:64rpx;padding:0 5rpx;border-radius:13rpx;color:#344054;background:#f1f4f7;font-size:18rpx}.buttons button:first-child{color:#9f2730;background:#fff0f1}.buttons button[disabled]{opacity:.42}.state{display:block;margin-top:12rpx;color:#2457e6;font-size:18rpx}.empty-panel{margin-top:18rpx}
.device-meta-item{display:flex;align-items:center;gap:5rpx}.device-meta-item text{color:inherit}
</style>
