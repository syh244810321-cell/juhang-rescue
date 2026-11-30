<script setup>
// 设备轨迹地图（「设备管理 → 轨迹」面板内嵌）。
// 只做一件事：把设备上报的 WGS-84 轨迹点画在高德二维底图上（起点 / 终点 / 回放点）。
// 与态势大屏共用同一套坐标约定：底层存 WGS-84，渲染前统一 wgsToGcj 转 GCJ-02。
import { nextTick, onBeforeUnmount, onMounted, ref, watch } from 'vue'
import { loadAmap, standardBasemap } from '../utils/amap.js'
import { wgsToGcj } from '../utils/coordinates.js'

const props = defineProps({
  // 轨迹点，元素形如 { longitude, latitude, reportedAt }，坐标为设备上报的 WGS-84
  points: { type: Array, default: () => [] },
  // 回放点（与 points 同构）；为空则不画回放标记
  playbackPoint: { type: Object, default: null },
  // 回放进行中时地图跟随回放点
  follow: { type: Boolean, default: false },
  height: { type: Number, default: 300 },
})

const container = ref(null)
const state = ref('loading') // loading | ready | empty | error
const hint = ref('')

let map = null
let core = null
let line = null
let startMarker = null
let endMarker = null
let playbackMarker = null
let resizeObserver = null
let epoch = 0

const toPosition = point => {
  const lng = Number(point?.longitude)
  const lat = Number(point?.latitude)
  if (!Number.isFinite(lng) || !Number.isFinite(lat) || (lng === 0 && lat === 0)) return null
  const g = wgsToGcj(lng, lat)
  return [g.lng, g.lat]
}
const usablePath = () => props.points.map(toPosition).filter(Boolean)

async function ensureMap() {
  if (map) return true
  const key = String(import.meta.env.VITE_AMAP_KEY || '').trim()
  if (!key) { state.value = 'error'; hint.value = '未配置地图 Key（VITE_AMAP_KEY），无法显示轨迹地图'; return false }
  if (!container.value) return false
  state.value = 'loading'
  const current = ++epoch
  try {
    // 插件列表与大屏保持完全一致：AMapLoader 对同一 key/version 只加载一次，
    // 两边参数不同会导致「谁先加载谁说了算」，大屏的 Buildings/ToolBar 就可能拿不到。
    const amap = await loadAmap()
    if (current !== epoch || !container.value) return false
    core = amap
    map = new core.Map(container.value, {
      zoom: 16,
      center: [120.6753, 28.0086],
      viewMode: '2D',
      layers: [standardBasemap(core)],
      pitch: 0,
      rotation: 0,
      rotateEnable: false,
      pitchEnable: false,
      zooms: [3, 20],
      features: ['bg', 'road', 'point'],
      showLabel: true,
      showBuildingBlock: false,
      // Muted blue-gray buildings: lighter roofs and shaded facades.
      roofColor: '#B8CFDF',
      wallColor: '#7899B2',
    })
    return true
  } catch (error) {
    state.value = 'error'
    hint.value = `轨迹地图加载失败：${error.message}`
    return false
  }
}

function clearTrack() {
  if (line) { line.setMap(null); line = null }
  if (startMarker) { startMarker.setMap(null); startMarker = null }
  if (endMarker) { endMarker.setMap(null); endMarker = null }
}

function renderPlayback(center) {
  if (!map || !core) return
  const position = toPosition(props.playbackPoint)
  if (!position) {
    if (playbackMarker) { playbackMarker.setMap(null); playbackMarker = null }
    return
  }
  const content = '<div class="track-playback-pin" role="img" aria-label="轨迹回放位置">▶</div>'
  if (!playbackMarker) {
    playbackMarker = new core.Marker({ position, content, offset: new core.Pixel(-14, -14), zIndex: 200 })
    playbackMarker.setMap(map)
  } else {
    playbackMarker.setPosition(position)
  }
  if (center) map.setCenter(position)
}

async function renderTrack(fit) {
  if (!(await ensureMap())) return
  const path = usablePath()
  clearTrack()
  if (!path.length) {
    // 没有点时保留地图（用户仍能看到设备所在区域），只收掉轨迹覆盖物
    renderPlayback(false)
    state.value = 'empty'
    return
  }
  state.value = 'ready'
  if (path.length > 1) {
    // 颜色与态势大屏的轨迹线保持一致，两侧看到同一条轨迹
    line = new core.Polyline({ path, strokeColor: '#ffd166', strokeWeight: 5, strokeOpacity: 0.9, lineJoin: 'round', zIndex: 120 })
    line.setMap(map)
  }
  startMarker = new core.Marker({ position: path[0], label: { content: '起点', direction: 'top' }, zIndex: 130, title: '轨迹起点' })
  endMarker = new core.Marker({ position: path[path.length - 1], label: { content: '终点', direction: 'top' }, zIndex: 130, title: '轨迹终点' })
  startMarker.setMap(map)
  endMarker.setMap(map)
  renderPlayback(false)
  if (fit) {
    const overlays = [line, startMarker, endMarker].filter(Boolean)
    if (overlays.length) map.setFitView(overlays, false, [40, 40, 40, 40])
  }
}

function fitView() {
  if (!map) return
  const overlays = [line, startMarker, endMarker].filter(Boolean)
  if (overlays.length) map.setFitView(overlays, false, [40, 40, 40, 40])
}

onMounted(async () => {
  await nextTick()
  await renderTrack(true)
  if (map && container.value && typeof ResizeObserver === 'function') {
    resizeObserver = new ResizeObserver(() => { if (map && typeof map.resize === 'function') map.resize() })
    resizeObserver.observe(container.value)
  }
})

onBeforeUnmount(() => {
  epoch += 1
  if (resizeObserver) { resizeObserver.disconnect(); resizeObserver = null }
  if (map) { map.destroy(); map = null }
  core = null
  line = null; startMarker = null; endMarker = null; playbackMarker = null
})

watch(() => props.points, () => renderTrack(true))
watch(() => props.playbackPoint, () => renderPlayback(props.follow))

defineExpose({ fitView })
</script>

<template>
  <div class="track-map" :style="{ height: height + 'px' }">
    <div ref="container" class="track-map-canvas"></div>
    <p v-if="state === 'error'" class="track-map-hint">{{ hint }}</p>
  </div>
</template>

<style scoped>
.track-map{position:relative;overflow:hidden;border:1px solid #dce9f5;border-radius:13px;background:linear-gradient(180deg,#fafdff,#f2f8fd)}
.track-map-canvas{width:100%;height:100%}
.track-map-hint{position:absolute;inset:0;display:grid;place-content:center;margin:0;padding:0 24px;color:#7d91a5;font-size:12px;text-align:center}
</style>
