<script setup>
import { computed, defineAsyncComponent, nextTick, onMounted, onUnmounted, ref, watch } from 'vue'
import { useRescue } from '../composables/useRescue.js'
import AiActionButton from './AiActionButton.vue'
const TerrainMap = defineAsyncComponent(() => import('./TerrainMap.vue'))
const mapEngine = ref('cesium')
const showHud = ref(false)
import { overviewIcon, mapIcon, devicesIcon, eventsIcon, heartbeatIcon, onlineIcon, personnelIcon, geofenceIcon, analyticsIcon, cameraIcon } from '../assets/icons/rescue/index.js'
const {
  view, deviceRows, events, openEvents, sosEvents, detectionEvents, activeGeofences, mapReady, recentAlerts, lastRefreshedAt,
  missionContext, message, mapFallbackMode, demoMode,
  fenceDraft, drawingFence, districtQuery, districtImport, searchResults, geofences, mapLayers, missionTrackActive, renderMarkers, selectedTrackDevice, selectedMapEvent, selectedMapDispatches, selectedMapFenceIds,
  eventTypeLabel, typeBadgeClass, statusLabel, formatTimeShort, changeEventStatus, focusEventOnMap,
  setFenceMode, createFence, startDrawFence, searchPlace, selectPlace, importDistrict, deleteFence, loadMap, unloadMap,
  deviceDisplayId,
} = useRescue()

async function switchMap(engine) {
  if (mapEngine.value === engine) return
  unloadMap(); mapFallbackMode.value = false; mapEngine.value = engine; showHud.value = engine === 'amap'
  await nextTick()
  if (engine === 'amap') loadMap()
}
onMounted(async () => { await nextTick(); if (mapEngine.value === 'amap') loadMap() })
onUnmounted(() => unloadMap())

const deviceHealth = computed(() => {
  const online = deviceRows.value.filter(item => item.online && !item.stale).length
  const delayed = deviceRows.value.filter(item => item.online && item.stale).length
  const offline = deviceRows.value.filter(item => !item.online).length
  return { online, heartbeatOnline: online + delayed, delayed, offline, total: deviceRows.value.length }
})

const recentEventTrend = computed(() => {
  const today = new Date()
  const buckets = Array.from({ length: 7 }, (_, index) => {
    const date = new Date(today)
    date.setHours(0, 0, 0, 0)
    date.setDate(date.getDate() - (6 - index))
    return { key: date.toDateString(), label: `${date.getMonth() + 1}/${date.getDate()}`, count: 0 }
  })
  const byDay = new Map(buckets.map(item => [item.key, item]))
  events.value.forEach(event => {
    const date = new Date(event.occurredAt)
    const bucket = Number.isNaN(date.getTime()) ? null : byDay.get(new Date(date.getFullYear(), date.getMonth(), date.getDate()).toDateString())
    if (bucket) bucket.count += 1
  })
  return buckets
})
const displayEventTrend = computed(() => recentEventTrend.value)
const hasEventTrend = computed(() => displayEventTrend.value.length > 0)
const eventTrendMax = computed(() => Math.max(...displayEventTrend.value.map(item => item.count), 1))
const missionLabel = computed(() => missionContext.value?.missionType || '待命巡检')
const syncLabel = computed(() => lastRefreshedAt.value ? formatTimeShort(lastRefreshedAt.value) : '等待同步')
const networkState = computed(() => message.value.startsWith('已连接') ? 'ONLINE' : 'CHECKING')
const demoMarkerPositions = { helmet_01: [67, 43], vest_01: [46, 59], helmet_02: [31, 28], vest_02: [76, 70] }
function demoMarkerStyle(device) {
  const [left, top] = demoMarkerPositions[device.deviceId] || [50, 50]
  return { left: `${left}%`, top: `${top}%` }
}
watch(mapLayers, () => { renderMarkers() }, { deep: true })
</script>

<template>
  <div class="view overview overview-command" :class="{ 'is-terrain': mapEngine === 'cesium', 'hud-visible': showHud }">
    <header class="topbar topbar--command command-header">
      <div class="command-brand">
        <div class="command-mark"><img :src="overviewIcon" alt=""></div>
        <div class="command-title"><p>JUHANG RESCUE · COMMAND CENTER</p><h2>炬航智能救援 <span>数字态势大屏</span></h2></div>
      </div>
      <div class="command-live"><i :class="networkState === 'ONLINE' ? 'is-online' : 'is-checking'"></i><span>{{ networkState === 'ONLINE' ? '数据链路正常' : '正在同步数据' }}</span><small>同步 {{ syncLabel }}</small><AiActionButton kind="SITUATION" label="分析当前态势" compact/></div>
      <div class="metrics screen-kpis">
        <div><img :src="onlineIcon" alt=""><b>{{ deviceHealth.heartbeatOnline }}/{{ deviceHealth.total || 0 }}</b><span>在线设备</span></div>
        <div class="metric--danger"><img :src="eventsIcon" alt=""><b>{{ openEvents.length }}</b><span>待处置事件</span></div>
        <div><img :src="mapIcon" alt=""><b>{{ activeGeofences.length }}</b><span>活动围栏</span></div>
        <div><img :src="cameraIcon" alt=""><b>{{ detectionEvents.length }}</b><span>识别记录</span></div>
      </div>
    </header>
    <div class="engine-bar" role="toolbar" aria-label="地图引擎与面板">
      <div><button :aria-pressed="mapEngine === 'cesium'" @click="switchMap('cesium')">Cesium 三维地形</button><button :aria-pressed="mapEngine === 'amap'" @click="switchMap('amap')">高德二维 / 围栏编辑</button></div>
      <span>GIS v3.1 · REGION / PLACES / CAMERA · 2026-10-03</span><button :aria-pressed="showHud" @click="showHud = !showHud">{{ showHud ? '收起' : '展开' }}业务面板</button>
    </div>
    <div class="overview-body">
      <main class="map-wrap map-stage" aria-label="救援地图态势">
        <div v-if="mapEngine === 'amap'" class="map-stage-head"><div><small>LIVE MAP</small><strong>救援区域实时态势</strong></div><span><i class="signal-dot"></i>{{ networkState === 'ONLINE' ? '定位数据已接入' : '等待设备定位' }}</span></div>
        <div class="map-canvas">
          <TerrainMap v-if="mapEngine === 'cesium'" @fallback="switchMap('amap')" />
          <div v-else-if="mapFallbackMode" class="demo-map-surface" aria-label="地图服务不可用时的业务对象示意面板">
            <div class="fallback-map-grid" aria-hidden="true"></div>
            <section class="fallback-map-status" aria-live="polite">
              <span class="fallback-map-status-icon">!</span>
              <div>
                <small>MAP SERVICE UNAVAILABLE</small>
                <strong>地图服务暂不可用</strong>
                <p>业务对象仍保留；以下相对位置仅用于演示，不代表真实地理底图。</p>
              </div>
              <b>FALLBACK</b>
            </section>
            <div v-for="device in (mapLayers.devices ? deviceRows : [])" :key="device.deviceId" class="demo-map-marker" :class="{ stale: device.stale, offline: !device.online }" :style="demoMarkerStyle(device)">
              <i></i><span>{{ device.displayId }}</span>
            </div>
            <div v-if="mapLayers.events" class="demo-map-label demo-map-label--north">北侧林道 · SOS 点位</div>
            <div v-if="mapLayers.geofences" class="demo-map-label demo-map-label--south">南侧安全集结区</div>
            <div class="fallback-map-objects">
              <small>已保留的业务对象</small>
              <div><span>设备</span><b>{{ deviceHealth.total }}</b></div>
              <div><span>事件</span><b>{{ events.length }}</b></div>
              <div><span>围栏</span><b>{{ activeGeofences.length }}</b></div>
            </div>
          </div>
          <div v-else id="map"></div>
          <div v-if="mapEngine === 'amap'" class="map-vignette" aria-hidden="true"></div>
          <div v-if="mapEngine === 'amap' && !mapReady" class="map-hint"><span>定位图层准备中</span><small>正在连接救援地理服务</small></div>
        </div>
        <details class="gis-layer-island" aria-label="GIS图层与图例">
          <summary class="gis-layer-head"><div><small>GIS LAYERS</small><strong>地图图层 ▾</strong></div><span>{{ mapEngine === 'cesium' ? 'WGS84' : mapFallbackMode ? '降级示意' : mapReady ? '已接入' : '准备中' }}</span></summary>
          <label><input v-model="mapLayers.devices" type="checkbox"><i class="gis-swatch gis-swatch--device"></i><span>设备定位</span><b>{{ deviceHealth.total }}</b></label>
          <label><input v-model="mapLayers.tracks" type="checkbox"><i class="gis-swatch gis-swatch--track"></i><span>历史轨迹</span><b>{{ missionTrackActive ? '任务中' : selectedTrackDevice ? '已选' : '—' }}</b></label>
          <label><input v-model="mapLayers.events" type="checkbox"><i class="gis-swatch gis-swatch--event"></i><span>事件点</span><b>{{ events.length }}</b></label>
          <label><input v-model="mapLayers.geofences" type="checkbox"><i class="gis-swatch gis-swatch--fence"></i><span>电子围栏</span><b>{{ activeGeofences.length }}</b></label>
          <label><input v-model="mapLayers.destinations" type="checkbox"><i class="gis-swatch gis-swatch--destination"></i><span>导航目的地</span><b>GIS</b></label>
          <p>设备 / 轨迹 / 围栏为 WGS84；目的地 GCJ-02 单独转换。点击地图事件可关联工单。</p>
        </details>
        <div v-if="mapEngine === 'amap'" class="map-overlay map-overlay--top"><span class="map-chip"><img :src="mapIcon" alt="">当前任务</span><b>{{ missionLabel }}</b><small>救援队员 01 · {{ syncLabel }}</small></div>
        <section v-if="selectedMapEvent" class="map-selection-context" aria-live="polite">
          <small>已定位事件</small><b>{{ eventTypeLabel(selectedMapEvent.type) }} · {{ deviceDisplayId(selectedMapEvent.deviceId) }}</b><p>{{ selectedMapEvent.summary || '现场事件' }}</p>
          <div><span>关联工单 {{ selectedMapDispatches.length }}</span><span>命中围栏 {{ selectedMapFenceIds.length }}</span><button v-if="selectedMapDispatches.length" @click="view = 'comm'">查看工单</button></div>
        </section>
        <div v-if="mapEngine === 'amap'" class="map-overlay map-overlay--bottom"><div><small>地图中心</small><strong>设备轨迹与事件点</strong></div><div class="map-overlay-stats"><span><b>{{ deviceHealth.heartbeatOnline }}</b>在线</span><span><b>{{ sosEvents.length }}</b>SOS</span><span><b>{{ activeGeofences.length }}</b>围栏</span></div></div>
        <div class="map-legend"><span><i class="legend-dot legend-dot--ok"></i>在线设备</span><span><i class="legend-dot legend-dot--warn"></i>识别事件</span><span><i class="legend-dot legend-dot--danger"></i>SOS 告警</span><span><img :src="geofenceIcon" alt="">电子围栏</span></div>
      </main>

      <aside v-show="showHud" class="hud-column hud-column--left" aria-label="设备与趋势概览">
        <section class="panel hud-panel health-panel">
          <div class="panel-head"><div><small class="eyebrow">FIELD STATUS</small><h3><img class="panel-icon" :src="heartbeatIcon" alt="">设备健康</h3></div><b>{{ deviceHealth.total || '--' }}</b></div>
          <div v-if="deviceHealth.total" class="health-list">
            <div><span class="health-dot health-dot--ok"></span><span>稳定在线</span><b>{{ deviceHealth.online }}</b></div>
            <div><span class="health-dot health-dot--warn"></span><span>数据滞后</span><b>{{ deviceHealth.delayed }}</b></div>
            <div><span class="health-dot health-dot--off"></span><span>离线设备</span><b>{{ deviceHealth.offline }}</b></div>
          </div>
          <p v-else class="empty compact-empty">暂无设备上报</p>
        </section>

        <section class="panel hud-panel trend-panel">
          <div class="panel-head"><div><small class="eyebrow">INCIDENT TREND</small><h3><img class="panel-icon" :src="analyticsIcon" alt="">近 7 日事件</h3></div><small>{{ demoMode ? '演示事件统计' : '接口事件统计' }}</small></div>
          <div v-if="hasEventTrend" class="event-chart" aria-label="近七日事件柱状图">
            <div v-for="day in displayEventTrend" :key="day.key" class="event-bar-item">
              <span class="event-bar-value">{{ day.count }}</span>
              <div class="event-bar-track"><i :style="{ height: `${Math.max(7, day.count / eventTrendMax * 100)}%` }"></i></div>
              <small>{{ day.label }}</small>
            </div>
          </div>
          <p v-else class="empty compact-empty">暂无事件数据</p>
        </section>
      </aside>

      <aside v-show="showHud" class="hud-column hud-column--right" aria-label="告警与围栏控制">
        <section class="panel hud-panel">
          <div class="panel-head"><h3>待处置事件</h3><button class="link-btn" @click="view = 'events'">全部 ›</button></div>
          <div class="event-list">
            <div v-for="event in openEvents.slice(0, 6)" :key="event.id" class="event-card" :class="`severity-${event.severity || 'NORMAL'}`">
              <div><b>{{ eventTypeLabel(event.type) }} · {{ deviceDisplayId(event.deviceId) }}</b><small>{{ event.summary || '事件' }} · {{ formatTimeShort(event.occurredAt) }}</small></div>
              <div><span :class="typeBadgeClass(event.type)">{{ statusLabel(event.status) }}</span><button @click="focusEventOnMap(event)">定位</button><button v-if="event.status === 'OPEN'" @click="changeEventStatus(event.id, 'ACKNOWLEDGED')">确认</button></div>
            </div>
            <p v-if="!openEvents.length" class="empty">暂无待处置事件</p>
          </div>
        </section>
        <section class="panel hud-panel alert-panel">
          <div class="panel-head"><h3>最新告警 / 识别</h3><button class="link-btn" @click="view = 'camera'">影像 ›</button></div>
          <div class="alert-feed">
            <div v-for="(alert, i) in recentAlerts" :key="i" class="alert-item" :class="alert.severity">
              <span>{{ formatTimeShort(alert.time) }}</span><p>{{ alert.text }}</p>
            </div>
            <p v-if="!recentAlerts.length" class="empty">暂无告警</p>
          </div>
        </section>
        <section class="panel hud-panel mission-panel">
          <div class="panel-head"><h3><img class="panel-icon" :src="personnelIcon" alt="">任务态势</h3><em>{{ missionLabel }}</em></div>
          <div class="mission-line"><span>任务场景</span><b>{{ missionContext?.scenario || '暂无任务场景' }}</b></div>
          <div class="mission-line"><span>识别记录</span><b>{{ detectionEvents.length }} 条</b></div>
          <div class="mission-line"><span>高危告警</span><b :class="{ 'text-danger': sosEvents.length }">{{ sosEvents.length ? `${sosEvents.length} 项需关注` : '暂无高危告警' }}</b></div>
        </section>
        <details class="panel hud-panel fence-console">
          <summary><span><small class="eyebrow">GEOFENCE CONTROL</small><b>电子围栏</b></span><em>展开控制台</em></summary>
          <div class="fence-console-body">
            <p v-if="mapEngine === 'cesium'" class="hint">三维模式显示围栏；圈划和地点搜索请先<button @click="switchMap('amap')">切换高德二维</button>。</p>
            <fieldset :disabled="mapEngine === 'cesium'" class="fence-edit-fields">
            <div class="fence-mode">
              <button :class="{ active: fenceDraft.shapeType === 'CIRCLE' }" @click="setFenceMode('CIRCLE')">圆形</button>
              <button :class="{ active: fenceDraft.shapeType === 'POLYGON' }" @click="setFenceMode('POLYGON')">多边形</button>
            </div>
            <form class="side-fence-form" @submit.prevent="createFence">
              <div class="side-fence-row"><input v-model="fenceDraft.name" required maxlength="80" placeholder="围栏名称"><select v-model="fenceDraft.type"><option value="DANGER">危险区</option><option value="MISSION">任务执行区</option><option value="SAFE">安全区</option></select></div>
              <template v-if="fenceDraft.shapeType === 'CIRCLE'">
                <div class="side-fence-row"><input v-model="fenceDraft.latitude" required type="number" step="any" placeholder="纬度"><input v-model="fenceDraft.longitude" required type="number" step="any" placeholder="经度"></div>
                <div class="side-fence-row"><input v-model="fenceDraft.radiusMeters" required type="number" min="10" max="10000" placeholder="半径米"><button>保存</button></div>
              </template>
              <template v-else><div class="side-fence-row"><span class="hint">已圈 {{ fenceDraft.points.length }} 个顶点</span><button>保存</button></div></template>
            </form>
            <button class="draw-btn full" :class="{ active: drawingFence }" @click="startDrawFence">{{ drawingFence ? '取消圈划' : fenceDraft.shapeType === 'POLYGON' ? '在地图上画多边形' : '在地图上圈圆' }}</button>
            <p class="hint">地点定位搜索</p>
            <div class="district-search"><input v-model="districtQuery" placeholder="如：某镇 / 某村 / 实验小学" @keyup.enter="searchPlace"><button @click="searchPlace">定位</button></div>
            <div v-if="searchResults.length" class="search-results"><button v-for="(poi, i) in searchResults" :key="i" class="search-result" @click="selectPlace(poi)"><b>{{ poi.name }}</b><small>{{ poi.pname || '' }}{{ poi.cityname || '' }}{{ poi.adname || '' }}{{ poi.address ? ' · ' + poi.address : '' }}</small></button></div>
            <p class="hint">区县边界导入</p>
            <div class="district-search"><input v-model="districtImport" placeholder="如：鹿城区" @keyup.enter="importDistrict"><button @click="importDistrict">导入</button></div>
            <div class="tag-list"><span v-for="fence in geofences" :key="fence.id" :class="fence.type === 'DANGER' ? 'tag-danger' : fence.type === 'MISSION' ? 'tag-mission' : 'tag-safe'">{{ fence.name }} · {{ fence.shapeType === 'POLYGON' ? '多边形' : Math.round(fence.radiusMeters) + 'm' }} <button @click="deleteFence(fence.id)">×</button></span><small v-if="!geofences.length" class="empty">尚无围栏</small></div>
            </fieldset>
          </div>
        </details>
      </aside>
    </div>
  </div>
</template>

<style scoped>
.engine-bar{display:flex;align-items:center;gap:10px;flex-wrap:wrap;padding:7px 16px;background:#f6fbff;border-bottom:1px solid #d9e6f2;color:#486377;font-size:12px}.engine-bar>div{display:flex;gap:6px}.engine-bar>span{margin-left:auto}.engine-bar button{min-height:32px;padding:5px 12px;border:1px solid #ccdbe9;border-radius:7px;background:#fff;color:#244c6b;font-size:12px;cursor:pointer}.engine-bar button[aria-pressed=true]{border-color:#1677ff;background:#e7f1ff;color:#145aba}.engine-bar button:focus-visible,.gis-layer-island summary:focus-visible{outline:3px solid #1677ff;outline-offset:2px}.gis-layer-island summary{cursor:pointer;list-style:none}.fence-edit-fields{margin:0;padding:0;border:0;min-width:0}.fence-edit-fields:disabled{opacity:.55}.is-terrain .gis-layer-island{left:auto;right:16px;top:83px}.is-terrain .map-legend{left:16px;bottom:30px}.is-terrain .map-selection-context{top:auto;bottom:116px;right:16px}.is-terrain.hud-visible .hud-column{top:155px}.is-terrain.hud-visible .hud-column--left{display:none!important}.is-terrain.hud-visible .hud-column--right{bottom:225px}.is-terrain.hud-visible .map-selection-context{right:255px}
.overview-command{--blue:#1677ff;--blue-soft:#e5f5ff;--line:rgba(184,221,245,.74);--text:#153b60;--muted:#587594;--warning:#f5b83d;--danger:#ef6b68;--ok:#25b98a;height:100vh;min-height:0;background:radial-gradient(circle at 72% 7%,rgba(71,211,255,.28),transparent 33%),linear-gradient(135deg,#eaf8ff 0%,#d9f0ff 52%,#f5fbff 100%);color:var(--text)}
.command-header{display:grid;grid-template-columns:minmax(270px,1fr) auto minmax(390px,1.2fr);gap:18px;align-items:center;min-height:82px;padding:12px 24px;background:linear-gradient(180deg,#fff,#f8fbff);box-shadow:0 8px 24px rgba(45,75,119,.08)}.command-brand{display:flex;align-items:center;gap:11px;min-width:0}.command-mark{width:38px;height:38px;display:grid;place-items:center;border:1px solid #cfe0fb;border-radius:11px;background:#eef4ff}.command-mark img{width:23px;height:23px}.command-title h2{font-size:19px;letter-spacing:.04em}.command-title h2 span{margin-left:6px;color:var(--blue);font-weight:500}.command-live{display:flex;align-items:center;gap:7px;white-space:nowrap;color:#527196;font-size:11px}.command-live i{width:8px;height:8px;border-radius:50%;background:var(--warning);box-shadow:0 0 0 5px rgba(240,173,71,.13)}.command-live i.is-online{background:var(--ok);box-shadow:0 0 0 5px rgba(67,185,143,.13)}.command-live small{color:var(--muted);font-size:10px}.screen-kpis{display:grid;grid-template-columns:repeat(4,minmax(80px,1fr));gap:8px}.screen-kpis>div{display:grid;grid-template-columns:18px 1fr;grid-template-rows:1fr 12px;column-gap:6px;min-width:0;padding:7px 9px;border:1px solid #e1eaf6;border-radius:11px;background:#f8faff}.screen-kpis img{width:16px;height:16px;grid-row:1/3;align-self:center}.screen-kpis b{color:var(--blue);font:700 17px/1 "Cascadia Mono",monospace}.screen-kpis span{color:var(--muted);font-size:9px}.screen-kpis .metric--danger b{color:var(--danger)}
.topbar--command{min-height:78px;padding:13px 24px;background:#fff;border-bottom:1px solid var(--line)}
.command-title p,.eyebrow{margin:0 0 4px;color:#7790b6;font:600 10px/1.2 ui-monospace,"Cascadia Mono",monospace;letter-spacing:.11em}.command-title h2{font-size:19px;color:var(--text);letter-spacing:.02em}.topbar--command .metrics{gap:10px}.topbar--command .metrics div{min-width:92px;padding:7px 11px;border:1px solid #e4eaf4;border-radius:12px;background:#f8faff}.topbar--command .metrics div:first-child{background:#eef4ff}.topbar--command .metrics b{color:var(--blue)}
.overview-command .overview-body{display:grid;grid-template-columns:205px minmax(0,1fr) 255px;grid-template-areas:"left map right";gap:13px;flex:1;min-height:0;padding:13px 15px 16px;overflow:hidden;background:transparent}
.map-stage{grid-area:map;position:relative;min-width:0;overflow:hidden;border:1px solid rgba(255,255,255,.88);border-radius:25px;background:linear-gradient(145deg,rgba(241,249,255,.82),rgba(255,255,255,.56));box-shadow:0 20px 46px rgba(45,121,181,.18),0 0 0 8px rgba(255,255,255,.2);isolation:isolate}.map-stage::before{content:"";position:absolute;inset:-24px;z-index:-1;background:radial-gradient(circle at 18% 20%,rgba(71,211,255,.42),transparent 34%),radial-gradient(circle at 86% 86%,rgba(111,187,255,.3),transparent 31%);filter:blur(20px)}.map-canvas{position:absolute;inset:0}.map-stage-head{position:absolute;z-index:5;top:15px;left:17px;right:17px;display:flex;align-items:flex-start;justify-content:space-between;pointer-events:none}.map-stage-head div{display:grid;gap:3px;padding:10px 13px;border:1px solid rgba(255,255,255,.82);border-left:3px solid var(--blue);border-radius:0 14px 14px 0;background:rgba(255,255,255,.7);box-shadow:0 10px 24px rgba(48,82,128,.12);backdrop-filter:blur(16px) saturate(140%)}.map-stage-head small{color:#517899;font:600 9px/1 ui-monospace,"Cascadia Mono",monospace;letter-spacing:.14em}.map-stage-head strong{font-size:14px;color:var(--text)}.map-stage-head>span{padding:8px 11px;border:1px solid rgba(255,255,255,.85);border-radius:999px;background:rgba(255,255,255,.68);box-shadow:0 8px 20px rgba(48,82,128,.1);backdrop-filter:blur(14px);color:#4f7192;font-size:10px}.map-vignette{position:absolute;inset:0;pointer-events:none;background:radial-gradient(circle at center,transparent 50%,rgba(25,100,160,.12) 100%)}
.map-stage::before,.map-atmosphere{display:none}.map-stage :deep(#map){height:100%;filter:saturate(1.12) contrast(1.06)}.map-stage :deep(.amap-logo),.map-stage :deep(.amap-copyright){opacity:.6!important}
.map-hint{z-index:2;gap:7px;background:linear-gradient(145deg,#eef4fd,#f9fbff)}.map-hint span{font-size:15px;color:#315baf;letter-spacing:.03em}.map-hint small{font-size:11px;color:var(--muted)}
.map-footer{position:absolute;z-index:4;bottom:14px;left:14px;right:14px;display:flex;justify-content:space-between;padding:10px 12px;border:1px solid rgba(218,227,240,.9);border-radius:11px;background:rgba(255,255,255,.9);box-shadow:0 4px 14px rgba(45,70,111,.08);color:#65758d;font-size:11px;backdrop-filter:blur(10px)}.signal-dot{display:inline-block;width:7px;height:7px;margin-right:6px;border-radius:50%;background:var(--ok);box-shadow:0 0 0 4px rgba(67,185,143,.12)}
.map-overlay{position:absolute;z-index:5;display:flex;align-items:center;gap:9px;border:1px solid rgba(205,220,242,.9);background:rgba(255,255,255,.9);box-shadow:0 8px 18px rgba(45,70,111,.1);backdrop-filter:blur(10px)}.map-overlay--top{right:14px;top:76px;padding:8px 10px;border-radius:10px}.map-chip{display:flex;align-items:center;gap:4px;color:#5c78a4;font-size:10px}.map-chip img{width:13px;height:13px}.map-overlay--top b{color:var(--blue);font-size:12px}.map-overlay--top small{color:var(--muted);font-size:9px}.map-overlay--bottom{left:14px;right:14px;bottom:54px;justify-content:space-between;padding:9px 12px;border-radius:10px}.map-overlay--bottom div:first-child{display:grid;gap:3px}.map-overlay--bottom small{color:var(--muted);font-size:9px}.map-overlay--bottom strong{font-size:12px;color:var(--text)}.map-overlay-stats{display:flex;gap:18px}.map-overlay-stats span{display:grid;gap:2px;color:var(--muted);font-size:9px;text-align:right}.map-overlay-stats b{color:var(--blue);font:700 15px/1 "Cascadia Mono",monospace}.map-legend{position:absolute;z-index:5;left:14px;bottom:14px;display:flex;flex-wrap:wrap;gap:9px;padding:7px 10px;border:1px solid #d8e3f0;border-radius:9px;background:rgba(255,255,255,.88);box-shadow:0 5px 14px rgba(45,70,111,.08);color:#65758d;font-size:10px}.legend-dot{display:inline-block;width:7px;height:7px;margin-right:4px;border-radius:50%}.legend-dot--ok{background:var(--ok)}.legend-dot--warn{background:var(--warning)}.legend-dot--danger{background:var(--danger)}.map-legend img{width:12px;height:12px;vertical-align:-2px}
.gis-layer-island{position:absolute;z-index:6;left:14px;top:76px;width:184px;padding:11px 12px;border:1px solid rgba(255,255,255,.86);border-radius:13px;background:rgba(255,255,255,.82);box-shadow:0 12px 27px rgba(45,70,111,.14);backdrop-filter:blur(15px) saturate(135%);color:#567491}.gis-layer-head{display:flex;align-items:flex-start;justify-content:space-between;gap:8px;padding-bottom:8px;border-bottom:1px solid rgba(215,230,243,.9)}.gis-layer-head div{display:grid;gap:3px}.gis-layer-head small{color:#7694b2;font:700 8px/1 ui-monospace,"Cascadia Mono",monospace;letter-spacing:.12em}.gis-layer-head strong{color:#315a80;font-size:13px}.gis-layer-head>span{padding:3px 6px;border-radius:999px;background:#e9f8f3;color:#339377;font-size:9px;white-space:nowrap}.gis-layer-island label{display:flex;align-items:center;gap:6px;min-height:30px;border-bottom:1px solid rgba(228,238,246,.9);font-size:10px;cursor:pointer}.gis-layer-island label:last-of-type{border-bottom:0}.gis-layer-island input{width:13px;height:13px;accent-color:#4b8ee6}.gis-layer-island label>span{flex:1}.gis-layer-island label>b{color:#8aa2b8;font-size:9px;font-weight:500}.gis-swatch{width:8px;height:8px;border-radius:50%;flex:none}.gis-swatch--device{background:#25b98a;box-shadow:0 0 0 3px rgba(37,185,138,.12)}.gis-swatch--track{background:#f0b34c}.gis-swatch--event{background:#ef6b68}.gis-swatch--fence{border:2px solid #5a9de9;background:transparent}.gis-swatch--destination{background:#8a6be4}.gis-layer-island p{margin:8px 0 0;color:#8ba0b4;font-size:9px;line-height:1.5}
.hud-column{display:flex;min-width:0;min-height:0;flex-direction:column;gap:16px;overflow:auto;padding:1px 2px 1px 1px}.hud-column--left{grid-area:left}.hud-column--right{grid-area:right}.hud-column::-webkit-scrollbar{width:4px}.hud-column::-webkit-scrollbar-thumb{border-radius:999px;background:#ced8e7}
.overview-command .hud-panel{margin:0;padding:14px;border:1px solid rgba(255,255,255,.84);border-left:1px solid rgba(255,255,255,.84);border-radius:18px;background:linear-gradient(145deg,rgba(255,255,255,.78),rgba(226,244,255,.54));box-shadow:0 14px 30px rgba(42,112,166,.11),inset 0 1px 0 rgba(255,255,255,.72);backdrop-filter:blur(18px) saturate(135%)}
.overview-command .panel-head h3{display:flex;align-items:center;gap:6px;font-size:14px;color:var(--text)}.panel-icon{width:17px;height:17px;object-fit:contain}.overview-command .panel-head>div>h3{margin:0}.overview-command .panel-head>b{color:var(--blue);font:700 25px/1 "Cascadia Mono",monospace}.overview-command .panel-head small{color:var(--muted)}.overview-command .link-btn{color:var(--blue)}.overview-command .empty{color:#8b98ac}.compact-empty{margin:9px 0 1px;padding:9px}.mission-panel{background:linear-gradient(145deg,#f7faff,#edf4ff)!important}.mission-panel .panel-head em{padding:4px 7px;border-radius:999px;background:var(--blue-soft);color:var(--blue);font-style:normal;font-size:10px}.mission-line{display:flex;justify-content:space-between;gap:8px;padding:8px 0;border-top:1px solid #e4ebf5;font-size:10px}.mission-line span{color:var(--muted)}.mission-line b{color:var(--text);font-weight:500;text-align:right}.text-danger{color:var(--danger)!important}
.health-list{display:grid;gap:9px;margin-top:12px}.health-list>div{display:grid;grid-template-columns:9px 1fr auto;gap:8px;align-items:center;padding:7px 8px;border-radius:10px;background:#f8faff;font-size:12px;color:#5d6d84}.health-list b{font:700 14px/1 "Cascadia Mono",monospace;color:var(--text)}.health-dot{width:7px;height:7px;border-radius:50%}.health-dot--ok{background:var(--ok)}.health-dot--warn{background:var(--warning)}.health-dot--off{background:#a9b5c7}
.event-chart{height:116px;display:flex;gap:8px;align-items:end;margin-top:10px}.event-bar-item{display:grid;grid-template-rows:16px 70px 14px;gap:3px;flex:1;min-width:0;text-align:center}.event-bar-value{font:600 11px/1 "Cascadia Mono",monospace;color:#45628f}.event-bar-track{display:flex;align-items:end;height:70px;border-bottom:1px solid #dfe6f1;background:linear-gradient(to top,#f1f5fb 1px,transparent 1px);background-size:100% 50%}.event-bar-track i{display:block;width:100%;min-height:3px;border-radius:6px 6px 2px 2px;background:linear-gradient(180deg,#7ca5ff,#3f74f6)}.event-bar-item small{font-size:9px;color:#8b98ac}
.overview-command .event-list{gap:7px}.overview-command .event-card{padding:9px;border-color:rgba(190,222,241,.78);border-radius:12px;background:rgba(248,252,255,.62);box-shadow:inset 0 1px 0 rgba(255,255,255,.7)}.overview-command .event-card b{font-size:11px;color:#273956}.overview-command .event-card small{color:#8491a5}.overview-command .alert-item{border-radius:11px;background:rgba(248,252,255,.62)}.overview-command .alert-item p{color:#42536d}.overview-command .alert-item.danger{border-left-color:var(--danger)}
.fence-console{flex-shrink:0}.fence-console summary{display:flex;align-items:center;justify-content:space-between;cursor:pointer;list-style:none}.fence-console summary::-webkit-details-marker{display:none}.fence-console summary b{display:block;color:var(--text);font-size:14px}.fence-console summary em{padding:5px 9px;border-radius:8px;background:var(--blue-soft);font-style:normal;color:var(--blue);font-size:11px}.fence-console[open] summary{padding-bottom:11px;border-bottom:1px solid var(--line)}.fence-console-body{padding-top:4px}.overview-command .hint{color:var(--muted)}
.overview-command .fence-mode button,.overview-command .draw-btn{border-color:#dbe4f1;border-radius:9px;color:#52647e;background:#f8faff}.overview-command .fence-mode button.active,.overview-command .draw-btn.active{border-color:#a9c0f9;background:var(--blue-soft);color:var(--blue);box-shadow:none}.overview-command .side-fence-row input,.overview-command .side-fence-row select,.overview-command .district-search input{border-color:#dfe6f0;border-radius:9px;background:#fff;color:var(--text)}.overview-command .side-fence-row button,.overview-command .district-search button{border-radius:9px;background:var(--blue)}.overview-command .tag-list{margin-top:10px}
@media (max-width:1220px){.overview-command .overview-body{grid-template-columns:repeat(2,minmax(0,1fr));grid-template-rows:minmax(420px,55vh) auto auto;grid-template-areas:"map map" "left left" "right right";overflow:auto}.hud-column{display:grid;grid-template-columns:repeat(2,minmax(0,1fr));overflow:visible}.hud-column--right{grid-template-columns:repeat(2,minmax(0,1fr))}.fence-console{grid-column:1/-1}.map-stage{min-height:420px}}
@media (max-width:720px){.topbar--command{min-height:72px;padding:10px 14px;align-items:flex-start}.command-title p{font-size:9px}.command-title h2{font-size:16px}.topbar--command .metrics{display:grid;grid-template-columns:repeat(2,1fr);width:190px}.topbar--command .metrics div{min-width:0;padding:5px}.topbar--command .metrics b{font-size:15px}.overview-command .overview-body{grid-template-columns:1fr;grid-template-rows:minmax(340px,48vh) auto auto;grid-template-areas:"map" "left" "right";padding:10px;gap:12px}.map-stage{min-height:340px;border-radius:14px}.hud-column,.hud-column--right{grid-template-columns:1fr}.map-footer span:last-child{display:none}.overview-command .hud-panel{padding:13px}}
@media (max-width:1220px){.command-header{grid-template-columns:1fr auto}.command-live{grid-column:2;grid-row:1;justify-self:end}.screen-kpis{grid-column:1/-1}.map-overlay--top{top:66px}}
@media (max-width:720px){.command-header{grid-template-columns:1fr;gap:8px;padding:10px 14px}.command-live{grid-column:auto;grid-row:auto;justify-self:start}.screen-kpis{grid-template-columns:repeat(2,1fr);width:100%}.map-overlay--top{left:10px;right:10px;top:66px}.map-overlay--bottom{left:10px;right:10px;bottom:52px}.map-overlay-stats{gap:9px}.map-legend{left:10px;right:10px;bottom:10px}.map-legend span:last-child{display:none}}
@media(prefers-reduced-motion:reduce){.overview-command *{transition:none!important;animation:none!important}}

/* 桌面大屏：地图铺满主体，信息卡悬浮在地图之上 */
@media (min-width:1221px){
  .overview-command .overview-body{display:block;position:relative;padding:13px 15px 16px;overflow:hidden}
  .overview-command .map-stage{position:absolute;inset:13px 15px 16px;z-index:1;min-height:0;width:auto}
  .overview-command .hud-column{position:absolute;top:28px;bottom:31px;z-index:8;width:218px;overflow:auto;padding:0 2px 2px;pointer-events:none}
  .overview-command .hud-column--left{left:28px}
  .overview-command .hud-column--right{right:28px}
  .overview-command .hud-column .hud-panel{pointer-events:auto}
  .overview-command .hud-column--left .hud-panel,.overview-command .hud-column--right .hud-panel{background:linear-gradient(145deg,rgba(255,255,255,.72),rgba(220,244,255,.42));backdrop-filter:blur(19px) saturate(145%)}
  .overview-command .hud-column--left .trend-panel{margin-top:auto}
  .overview-command .hud-column--right .fence-console{margin-top:auto}
  .overview-command .map-stage-head{left:258px;right:258px}
  .overview-command .map-overlay--top{right:258px}
  .overview-command .map-overlay--bottom{left:258px;right:258px}
  .overview-command .map-legend{left:258px}
}
.demo-map-surface{position:absolute;inset:0;overflow:hidden;background:linear-gradient(145deg,#eef5fb 0%,#e6eef7 48%,#f3f7fb 100%)}.fallback-map-grid{position:absolute;inset:0;opacity:.55;background-image:linear-gradient(rgba(126,158,190,.16) 1px,transparent 1px),linear-gradient(90deg,rgba(126,158,190,.16) 1px,transparent 1px);background-size:44px 44px}.fallback-map-grid::after{content:"";position:absolute;inset:13% 24%;border:1px dashed rgba(102,139,174,.35);border-radius:24px;background:rgba(255,255,255,.22)}.fallback-map-status{position:absolute;z-index:4;left:50%;top:50%;display:flex;align-items:center;gap:12px;width:min(450px,calc(100% - 300px));transform:translate(-50%,-50%);padding:17px 18px;border:1px solid rgba(196,213,230,.96);border-radius:16px;background:rgba(255,255,255,.9);box-shadow:0 14px 32px rgba(64,99,132,.13);backdrop-filter:blur(12px)}.fallback-map-status-icon{display:grid;place-items:center;width:31px;height:31px;border-radius:10px;background:#fff1df;color:#b97825;font:800 18px/1 ui-monospace,"Cascadia Mono",monospace}.fallback-map-status div{display:grid;gap:4px;min-width:0}.fallback-map-status small{color:#b47a31;font:700 9px/1 ui-monospace,"Cascadia Mono",monospace;letter-spacing:.1em}.fallback-map-status strong{color:#284e73;font-size:15px}.fallback-map-status p{margin:0;color:#7189a0;font-size:10px;line-height:1.5}.fallback-map-status>b{margin-left:auto;padding:5px 7px;border-radius:7px;background:#fff1df;color:#b97825;font:700 9px/1 ui-monospace,"Cascadia Mono",monospace}.demo-map-marker{position:absolute;z-index:5;display:flex;align-items:center;gap:5px;transform:translate(-50%,-50%);padding:4px 7px 4px 5px;border:1px solid rgba(255,255,255,.96);border-radius:999px;background:rgba(255,255,255,.94);box-shadow:0 5px 14px rgba(43,83,112,.18);color:#315674;font:600 10px/1 ui-monospace,"Cascadia Mono",monospace;white-space:nowrap}.demo-map-marker i{width:10px;height:10px;border-radius:50%;background:#25b98a;box-shadow:0 0 0 4px rgba(37,185,138,.18)}.demo-map-marker.stale i{background:#f0ad47;box-shadow:0 0 0 4px rgba(240,173,71,.18)}.demo-map-marker.offline i{background:#a9b5c7;box-shadow:0 0 0 4px rgba(169,181,199,.18)}.demo-map-label{position:absolute;z-index:5;padding:6px 9px;border:1px solid rgba(255,255,255,.9);border-radius:8px;background:rgba(255,255,255,.8);color:#527491;font-size:10px;box-shadow:0 5px 14px rgba(43,83,112,.1);backdrop-filter:blur(8px)}.demo-map-label--north{left:52%;top:28%}.demo-map-label--south{left:23%;top:73%}.fallback-map-objects{position:absolute;z-index:5;right:18px;bottom:18px;display:grid;grid-template-columns:repeat(3,auto);gap:7px 12px;padding:10px 12px;border:1px solid rgba(196,213,230,.9);border-radius:11px;background:rgba(255,255,255,.86);box-shadow:0 7px 18px rgba(43,83,112,.1);color:#67819a;font-size:9px}.fallback-map-objects small{grid-column:1/-1;color:#5b7896;font-weight:700}.fallback-map-objects div{display:grid;gap:2px}.fallback-map-objects b{color:#2c5d8b;font:700 14px/1 "Cascadia Mono",monospace}
.map-selection-context{position:absolute;z-index:5;top:120px;right:14px;width:min(248px,calc(100% - 28px));padding:10px 11px;border:1px solid rgba(142,177,244,.76);border-radius:11px;background:rgba(248,252,255,.92);box-shadow:0 8px 18px rgba(45,70,111,.12);backdrop-filter:blur(10px)}.map-selection-context>small{display:block;color:#6584ad;font:700 9px/1 ui-monospace,"Cascadia Mono",monospace;letter-spacing:.08em}.map-selection-context>b{display:block;overflow:hidden;margin-top:5px;color:var(--text);font-size:12px;text-overflow:ellipsis;white-space:nowrap}.map-selection-context>p{margin:4px 0 8px;overflow:hidden;color:var(--muted);font-size:10px;text-overflow:ellipsis;white-space:nowrap}.map-selection-context>div{display:flex;align-items:center;gap:7px;flex-wrap:wrap}.map-selection-context span{padding:3px 6px;border-radius:6px;background:#edf4ff;color:#4772c4;font-size:9px}.map-selection-context button{margin-left:auto;padding:4px 7px;border:0;border-radius:7px;background:var(--blue);color:#fff;font-size:10px;cursor:pointer}@media(min-width:1221px){.map-selection-context{right:258px}}@media(max-width:720px){.map-selection-context{top:112px;left:10px;right:10px;width:auto}}
.is-terrain:not(.hud-visible) .overview-body{grid-template-rows:minmax(340px,1fr)}
@media(min-width:900px){.overview-command{height:100dvh;flex:1;overflow:hidden}.engine-bar{flex-shrink:0}.overview-command>.overview-body{flex:1;min-height:0}.overview-command .command-header{flex-shrink:0}}
@media(max-width:900px){.terrain-tools{max-width:100%}}
@media(max-width:720px){.is-terrain .gis-layer-island{top:244px;left:auto;right:9px;width:174px;padding:8px 9px}.is-terrain .gis-layer-island:not([open]){width:auto;min-width:112px}.is-terrain .map-legend{left:8px;right:8px;bottom:8px}.is-terrain .map-selection-context{top:auto;bottom:104px;left:8px;right:8px;width:auto}}
</style>
<style scoped>
.is-terrain .gis-layer-island{top:104px;right:14px}.is-terrain .map-selection-context{top:188px;right:14px}.is-terrain .map-legend{left:auto;right:70px;bottom:14px}
@media(max-width:1100px){.is-terrain .gis-layer-island{top:144px}.is-terrain .map-selection-context{top:226px}}
@media(max-width:720px){.is-terrain .gis-layer-island{top:244px;right:9px}.is-terrain .map-selection-context{top:auto;bottom:112px;right:8px;left:8px}.is-terrain .map-legend{right:8px;left:8px;bottom:8px}}
</style>
