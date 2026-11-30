<script setup>
import { computed, onMounted, onUnmounted, ref, watch } from 'vue'
import { request } from '../../utils/request.js'
import { wgsToGcj } from '../../utils/geo.js'
import { readCache, writeCache } from '../../utils/cache.js'

const devices = ref([])
const presence = ref([])
const events = ref([])
const selectedId = ref('')
const selectedEvent = ref(null)
const filter = ref('ALL')
const loading = ref(false)
const weather = ref(null)
const center = ref({ latitude: 28.0086, longitude: 120.6753 })
let timer, weatherTimer
const weatherAlertCount = computed(() => (weather.value?.alarms || []).length)

const presenceById = computed(() => Object.fromEntries(presence.value.map(item => [item.deviceId, item])))
const deviceCards = computed(() => devices.value.map(item => {
  const seen = presenceById.value[item.deviceId]?.lastSeenAt
  const seconds = seen ? Math.max(0, Math.floor((Date.now() - new Date(seen).getTime()) / 1000)) : null
  return { ...item, seconds, online: presenceById.value[item.deviceId]?.status === 'ONLINE' && seconds !== null && seconds <= 75 }
}))
const openEvents = computed(() => events.value.filter(item => item.status !== 'RESOLVED'))
const visibleDevices = computed(() => deviceCards.value.filter(item => {
  if (filter.value === 'ONLINE') return item.online
  if (filter.value === 'ALERT') return openEvents.value.some(event => event.deviceId === item.deviceId)
  return true
}))
const selected = computed(() => deviceCards.value.find(item => item.deviceId === selectedId.value) || visibleDevices.value[0] || null)
const deviceMarkers = computed(() => visibleDevices.value.filter(item => item.latitude != null && item.longitude != null).map((item, index) => {
  const point = wgsToGcj(item.longitude, item.latitude)
  return { id: index + 1, latitude: point.lat, longitude: point.lng, width: 30, height: 30, iconPath: '/static/tabbar/map-active.png', title: item.deviceId, callout: { content: `${item.deviceId} · ${item.online ? '在线' : '需检查'}`, display: selectedId.value === item.deviceId ? 'ALWAYS' : 'BYCLICK', color: '#172033', bgColor: '#ffffff', borderRadius: 8, padding: 7 } }
}))
const visionEvents = computed(() => openEvents.value.filter(item => item.type === 'VISION' && item.latitude != null && item.longitude != null))
const markers = computed(() => [...deviceMarkers.value, ...visionEvents.value.map((item, index) => {
  const point = wgsToGcj(item.longitude, item.latitude)
  const label = ({ person: '疑似人员', cat: '疑似猫', dog: '疑似狗' }[item.detectedClass]) || '视觉识别'
  return { id: deviceMarkers.value.length + index + 1, latitude: point.lat, longitude: point.lng, width: 28, height: 28, iconPath: '/static/tabbar/alert-active.png', title: label, callout: { content: `${label} · ${Number.isFinite(item.confidence) ? Math.round(item.confidence * 100) + '%' : '待确认'}`, display: 'BYCLICK', color: '#9a5b0b', bgColor: '#fff5e8', borderRadius: 8, padding: 7 } }
})])

watch(markers, value => { if (value.length) center.value = { latitude: value[0].latitude, longitude: value[0].longitude } }, { immediate: true })
watch(selectedId, loadWeather)

function age(seconds) { return !Number.isFinite(seconds) ? '无心跳记录' : seconds < 60 ? `${seconds} 秒前更新` : `${Math.floor(seconds / 60)} 分钟前更新` }
function onMarker(event) { const markerId = event.detail.markerId; if (markerId <= deviceMarkers.value.length) { const item = visibleDevices.value[markerId - 1]; if (item) { selectedId.value = item.deviceId; selectedEvent.value = null } } else { selectedEvent.value = visionEvents.value[markerId - deviceMarkers.value.length - 1] || null } }
function go(url) { uni.navigateTo({ url }) }
async function loadWeather() {
  const cacheKey = `weather-${selectedId.value || 'default'}`
  try {
    const path = selectedId.value ? `/weather/context?deviceId=${encodeURIComponent(selectedId.value)}` : '/weather/context'
    weather.value = await request(path)
    writeCache(cacheKey, weather.value)
  } catch (e) {
    const cached = readCache(cacheKey)
    if (cached) weather.value = cached
  }
}
async function refresh() {
  loading.value = true
  try {
    const [latest, online, recent] = await Promise.all([request('/devices/latest'), request('/devices/presence'), request('/events')])
    devices.value = latest
    presence.value = online
    events.value = recent
    writeCache('map', { devices: latest, presence: online, events: recent, savedAt: new Date().toISOString() })
    if (!deviceCards.value.some(item => item.deviceId === selectedId.value)) selectedId.value = deviceCards.value[0]?.deviceId || ''
  } catch (e) {} finally { loading.value = false }
}

onMounted(() => { const cached = readCache('map'); if (cached) { devices.value = cached.devices || []; presence.value = cached.presence || []; events.value = cached.events || [] } const cachedWeather = readCache(`weather-${selectedId.value || 'default'}`); if (cachedWeather) weather.value = cachedWeather; refresh(); loadWeather(); timer = setInterval(refresh, 8000); weatherTimer = setInterval(loadWeather, 600000) })
onUnmounted(() => { clearInterval(timer); clearInterval(weatherTimer) })
</script>

<template>
  <view class="screen map-screen">
    <view class="screen-head">
      <view><text class="screen-title">现场地图</text><view class="screen-subtitle"><text class="status-dot"></text><text>{{ markers.length }} 个有效定位 · {{ openEvents.length }} 项待处置</text></view></view>
      <button class="icon-button" :loading="loading" aria-label="刷新地图" @click="refresh"><image src="/static/icons/refresh.svg" /></button>
    </view>

    <scroll-view scroll-x class="filter-scroll" :show-scrollbar="false">
      <view class="filters">
        <text v-for="item in [{id:'ALL',label:'全部设备'},{id:'ALERT',label:`告警 ${openEvents.length}`},{id:'ONLINE',label:'仅在线'}]" :key="item.id" :class="{ active: filter === item.id }" @click="filter = item.id">{{ item.label }}</text>
      </view>
    </scroll-view>

    <view class="weather-chip"><image src="/static/icons/weather-cloud.svg"/><view><text>现场天气 · {{ weather?.current?.humidityPct == null ? '--' : weather.current.humidityPct + '%' }} 湿度</text><strong>{{ weather?.current ? `${weather.location?.name || '现场'} · ${weather.current.text || '未知'} ${weather.current.temperatureC ?? '--'}℃` : (weather?.message || '天气数据加载中') }}</strong></view><text :class="['weather-risk-label', `risk-${(weather?.risk?.level || 'UNKNOWN').toLowerCase()}`]">{{ weatherAlertCount ? `${weatherAlertCount} 条预警` : (weather?.risk?.label || '待获取') }}</text></view>

    <view class="surface map-stage">
      <map v-if="markers.length" class="map" :latitude="center.latitude" :longitude="center.longitude" :scale="15" :markers="markers" @markertap="onMarker" />
      <view v-else class="map-empty">
        <view class="map-grid"></view><view class="radar-ring ring-a"></view><view class="radar-ring ring-b"></view>
        <image src="/static/icons/location.svg" />
        <strong>等待有效定位</strong>
        <text>设备上报经纬度后，将自动显示人员位置、事件点与历史轨迹。</text>
      </view>
      <view class="map-legend"><view><text class="blue"></text><text>设备</text></view><view><text class="red"></text><text>告警</text></view><view><text class="gray"></text><text>离线</text></view></view>
    </view>

    <view v-if="selectedEvent" class="surface device-sheet event-sheet">
      <view class="sheet-head"><view><strong>{{ ({ person: '疑似人员', cat: '疑似猫', dog: '疑似狗' }[selectedEvent.detectedClass]) || '视觉识别' }}</strong><text class="event-pending">{{ selectedEvent.aiReviewDecision==='CONFIRMED'?'已确认':selectedEvent.aiReviewDecision==='FALSE_POSITIVE'?'误报':'待确认' }}</text></view><text>{{ selectedEvent.deviceId }}</text></view>
      <view class="event-facts"><view><text>置信度</text><strong>{{ Number.isFinite(selectedEvent.confidence) ? Math.round(selectedEvent.confidence*100)+'%' : '--' }}</strong></view><view><text>发现时间</text><strong>{{ new Date(selectedEvent.occurredAt).toLocaleTimeString([], {hour:'2-digit',minute:'2-digit'}) }}</strong></view></view>
      <view class="sheet-actions"><button class="primary" @click="uni.switchTab({url:'/pages/incidents/incidents'})">进入处置</button><button @click="go('/pages/camera/camera')"><image src="/static/icons/camera.svg"/>现场影像</button></view>
    </view>
    <view v-else-if="selected" class="surface device-sheet">
      <view class="sheet-head"><view><strong>{{ selected.deviceId }}</strong><text :class="selected.online ? 'online' : 'offline'">{{ selected.online ? '在线' : '需要检查' }}</text></view><text>{{ age(selected.seconds) }}</text></view>
      <view class="vital-row">
        <view><text>心率</text><strong class="numeric">{{ selected.heartRate ?? '--' }}<small>bpm</small></strong></view>
        <view><text>血氧</text><strong class="numeric">{{ selected.spo2 ?? '--' }}<small>%</small></strong></view>
        <view><text>温度</text><strong class="numeric">{{ selected.temperature ?? '--' }}<small>℃</small></strong></view>
      </view>
      <view class="sheet-actions"><button @click="go('/pages/devices/devices')"><image src="/static/icons/route.svg"/>查看轨迹</button><button @click="go('/pages/camera/camera')"><image src="/static/icons/camera.svg"/>现场影像</button><button class="primary" @click="go('/pages/communications/communications')"><image src="/static/icons/send.svg"/>发送指令</button></view>
    </view>

    <view v-else class="surface empty-panel compact"><image src="/static/icons/device.svg"/><strong>暂无接入设备</strong><text>后台连接正常后，设备会自动出现在这里。</text></view>

    <view class="section-heading"><text>设备列表</text><text>{{ visibleDevices.length }} 台</text></view>
    <scroll-view scroll-x class="device-scroll" :show-scrollbar="false"><view class="device-rail"><view v-for="item in visibleDevices" :key="item.deviceId" :class="['rail-card', { selected: item.deviceId === selected?.deviceId }]" @click="selectedId = item.deviceId"><text :class="item.online ? 'online-dot' : 'offline-dot'"></text><view><strong>{{ item.deviceId }}</strong><text>{{ age(item.seconds) }}</text></view></view></view></scroll-view>
  </view>
</template>

<style>
.map-screen { padding-bottom: 40rpx; }
.icon-button { display: flex; width: 76rpx; height: 76rpx; flex: 0 0 76rpx; align-items: center; justify-content: center; padding: 0; border-radius: 24rpx; background: #101b2d; }
.icon-button image { width: 38rpx; height: 38rpx; }
.filter-scroll { width: 100%; margin-bottom: 18rpx; white-space: nowrap; }
.filters { display: inline-flex; gap: 12rpx; padding-right: 20rpx; }
.filters text { min-height: 66rpx; padding: 16rpx 25rpx; border: 1rpx solid #e1e7ee; border-radius: 99rpx; color: #667085; background: #fff; font-size: 23rpx; }
.filters .active { color: #fff; border-color: #2457e6; background: #2457e6; }
.weather-chip{display:flex;align-items:center;gap:12rpx;margin-bottom:18rpx;padding:15rpx 17rpx;border:1rpx solid #dce6ef;border-radius:18rpx;background:linear-gradient(100deg,#f8fcff,#eef7fb)}.weather-chip>image{width:45rpx;height:45rpx;flex:0 0 45rpx}.weather-chip>view{display:flex;min-width:0;flex:1;flex-direction:column;gap:3rpx}.weather-chip>view text{color:#8a94a6;font-size:17rpx}.weather-chip>view strong{overflow:hidden;color:#344054;font-size:20rpx;text-overflow:ellipsis;white-space:nowrap}.weather-risk-label{padding:5rpx 9rpx;border-radius:99rpx;color:#178c61;background:#eaf8f2;font-size:17rpx}.weather-risk-label.risk-medium{color:#9a5b0b;background:#fff2c7}.weather-risk-label.risk-high{color:#b54708;background:#ffe5d3}
.map-stage { position: relative; overflow: hidden; height: 570rpx; }
.map { width: 100%; height: 100%; }
.map-empty { position: relative; display: flex; height: 100%; overflow: hidden; align-items: center; justify-content: center; flex-direction: column; padding: 40rpx; text-align: center; background: linear-gradient(145deg, #eaf1fb, #f8fbff); }
.map-grid { position: absolute; inset: 0; opacity: .55; background-image: linear-gradient(#d5e0ee 1rpx, transparent 1rpx), linear-gradient(90deg, #d5e0ee 1rpx, transparent 1rpx); background-size: 56rpx 56rpx; }
.radar-ring { position: absolute; border: 2rpx solid rgba(36,87,230,.12); border-radius: 50%; }
.ring-a { width: 380rpx; height: 380rpx; }.ring-b { width: 220rpx; height: 220rpx; }
.map-empty image { z-index: 1; width: 74rpx; height: 74rpx; padding: 16rpx; border-radius: 50%; background: #fff; box-shadow: 0 12rpx 30rpx rgba(36,87,230,.15); }
.map-empty strong { z-index: 1; margin-top: 22rpx; color: #172033; font-size: 29rpx; }
.map-empty text { z-index: 1; max-width: 480rpx; margin-top: 10rpx; color: #667085; font-size: 22rpx; line-height: 1.55; }
.map-legend { position: absolute; left: 18rpx; bottom: 18rpx; display: flex; gap: 18rpx; padding: 12rpx 16rpx; border: 1rpx solid rgba(229,234,240,.92); border-radius: 14rpx; background: rgba(255,255,255,.94); }
.map-legend>view { display: flex; align-items: center; gap: 7rpx; }.map-legend>view>text:last-child { color: #667085; font-size: 19rpx; }.map-legend i { width: 12rpx; height: 12rpx; border-radius: 50%; }.blue{background:#2457e6}.red{background:#e5484d}.gray{background:#98a2b3}
.device-sheet { margin-top: 18rpx; padding: 24rpx; }
.sheet-head { display: flex; align-items: flex-start; justify-content: space-between; gap: 20rpx; }.sheet-head > view { display: flex; align-items: center; gap: 12rpx; }.sheet-head strong { font-size: 29rpx; }.sheet-head > text { color: #8a94a6; font-size: 20rpx; }.online,.offline { padding: 5rpx 11rpx; border-radius: 99rpx; font-size: 18rpx; }.online{color:#178c61;background:#eaf8f2}.offline{color:#b54708;background:#fff5e8}
.vital-row { display: grid; grid-template-columns: repeat(3,1fr); margin: 22rpx 0; padding: 20rpx 0; border-top: 1rpx solid #e8edf2; border-bottom: 1rpx solid #e8edf2; }.vital-row view { padding-left: 18rpx; border-left: 1rpx solid #e8edf2; }.vital-row view:first-child { padding-left: 0; border-left: 0; }.vital-row text { display: block; color: #667085; font-size: 19rpx; }.vital-row strong { display: block; margin-top: 6rpx; color: #172033; font-size: 29rpx; }.vital-row small { margin-left: 4rpx; color: #8a94a6; font-size: 17rpx; }
.sheet-actions { display: grid; grid-template-columns: repeat(3,1fr); gap: 10rpx; }.sheet-actions button { display: flex; min-height: 72rpx; align-items: center; justify-content: center; gap: 7rpx; padding: 0 7rpx; border-radius: 15rpx; color: #344054; background: #f1f4f7; font-size: 20rpx; }.sheet-actions image { width: 28rpx; height: 28rpx; }.sheet-actions .primary { color: #fff; background: #2457e6; }.sheet-actions .primary image { filter: brightness(0) invert(1); }
.compact { min-height: 260rpx; margin-top: 18rpx; }
.device-scroll { width: 100%; white-space: nowrap; }.device-rail { display: inline-flex; gap: 12rpx; padding: 2rpx 20rpx 8rpx 2rpx; }.rail-card { display: flex; width: 280rpx; align-items: center; gap: 13rpx; padding: 20rpx; border: 1rpx solid #e2e7ee; border-radius: 20rpx; background: #fff; }.rail-card.selected { border-color: #9eb6ff; box-shadow: 0 6rpx 18rpx rgba(36,87,230,.1); }.rail-card > text { width: 14rpx; height: 14rpx; flex: 0 0 14rpx; border-radius: 50%; }.online-dot{background:#178c61}.offline-dot{background:#98a2b3}.rail-card view { min-width: 0; }.rail-card strong,.rail-card view text { display: block; }.rail-card strong { overflow: hidden; color: #172033; font-size: 23rpx; text-overflow: ellipsis; }.rail-card view text { margin-top: 5rpx; color: #8a94a6; font-size: 18rpx; }
.map-legend .blue,.map-legend .red,.map-legend .gray{display:inline-block;width:12rpx;height:12rpx;border-radius:50%}
.event-sheet{border-left:6rpx solid #d98218}.event-pending{padding:5rpx 10rpx;border-radius:99rpx;color:#9a5b0b;background:#fff5e8;font-size:17rpx}.event-facts{display:grid;grid-template-columns:1fr 1fr;margin:20rpx 0;padding:17rpx 0;border-top:1rpx solid #e8edf2;border-bottom:1rpx solid #e8edf2}.event-facts view{display:flex;flex-direction:column;gap:5rpx;padding-left:16rpx;border-left:1rpx solid #e8edf2}.event-facts view:first-child{padding-left:0;border-left:0}.event-facts text{color:#667085;font-size:18rpx}.event-facts strong{font-size:24rpx}
</style>
