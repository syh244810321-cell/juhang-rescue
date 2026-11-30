<script setup>
import { computed, ref } from 'vue'
import { useRescue } from '../composables/useRescue.js'
import AiActionButton from './AiActionButton.vue'
import EquipmentBindingPanel from './EquipmentBindingPanel.vue'
import TrackMap from './TrackMap.vue'
const {
  deviceRows, commandState, selectedTrackDevice, trackHours, trackPoints, trackSummary, trackQuality, trackRejectedPoints, trackPlaybackIndex, trackPlaybackSpeed, trackPlaybackRunning, playbackTrackPoint, lastRefreshedAt, formatTimeShort, formatTrackDistance, sendCommand, loadTrack, toggleTrackPlayback, setTrackPlaybackIndex, setTrackPlaybackSpeed,
  selfCheckByDevice, catalogFor, deviceTypeFromId,
} = useRescue()

const onlineCount = computed(() => deviceRows.value.filter(device => device.online && !device.stale).length)
const staleCount = computed(() => deviceRows.value.filter(device => device.online && device.stale).length)
const sosCount = computed(() => deviceRows.value.filter(device => device.sos).length)
const gpsCount = computed(() => deviceRows.value.filter(device => device.latitude != null && device.longitude != null).length)
// 轨迹绘制已交给 TrackMap.vue（内嵌高德二维地图，画真实地理轨迹）。
// 这里原先把经纬度归一化到 0~800×0~240 画抽象折线，只保留趋势、不表达地理关系，已移除。
// 过滤提示：把「停驻抖动合并」（正常数据的压缩）与真正的「异常点」分开表述，避免被误读成轨迹数据质量差。
const anomalyReasons = computed(() => [...new Set(trackRejectedPoints.value.filter(point => point.reason !== '静止抖动合并').map(point => point.reason))])
const trackRejectedSummary = computed(() => {
  const parts = []
  if (trackQuality.value.filtered) {
    const detail = anomalyReasons.value.slice(0, 2).join('、')
    parts.push(`已忽略 ${trackQuality.value.filtered} 个异常点${detail ? '：' + detail + (anomalyReasons.value.length > 2 ? '…' : '') : ''}`)
  }
  if (trackQuality.value.merged) parts.push(`${trackQuality.value.merged} 个停驻抖动点已合并`)
  return parts.join('；')
})
const playbackProgress = computed({
  get: () => trackPlaybackIndex.value,
  set: value => setTrackPlaybackIndex(value),
})
const playbackButtonLabel = computed(() => trackPlaybackRunning.value ? '暂停' : trackPlaybackIndex.value >= trackPoints.value.length - 1 ? '重播' : '播放')
const healthSummary = computed(() => {
  if (!deviceRows.value.length) return '等待设备上报后，这里会显示在线率、数据新鲜度和定位覆盖。'
  if (sosCount.value) return `${sosCount.value} 台设备正在求救，建议先确认事件和现场位置。`
  if (staleCount.value) return `${staleCount.value} 台设备数据滞后，建议检查网络链路或重新唤醒设备。`
  if (!onlineCount.value) return '当前没有新鲜在线设备，请检查供电、Wi-Fi 和 MQTT 连接。'
  return '设备链路稳定，可继续查看轨迹、事件和现场影像。'
})

// 模块状态显示：与旧版保持一致，离线时统一显示「已离线」。
function checkFor(deviceId) { return selfCheckByDevice.value[deviceId] || null }
function isOffline(device) { return !device.online }
function moduleDisplay(value) {
  if (value == null || value === '') return '未上报'
  const v = String(value).trim().toUpperCase()
  if (v === '未装') return '未安装'
  if (['OK', '正常', '启动', '1', 'TRUE', 'ON'].includes(v)) return '已启动'
  if (['FAIL', '异常', '0', 'FALSE', 'OFF'].includes(v)) return '未启动'
  return '已启动'
}
function stateClassFor(device, key) {
  if (isOffline(device)) return 'off'
  const value = (checkFor(device.deviceId) || {})[key]
  if (value == null || value === '') return 'none'
  if (String(value).trim().toUpperCase() === '未装') return 'na'
  return moduleDisplay(value) === '已启动' ? 'ok' : 'fail'
}
function statusTextFor(device, key) {
  if (isOffline(device)) return '已离线'
  return moduleDisplay((checkFor(device.deviceId) || {})[key])
}
function headNoteFor(device) {
  const rec = checkFor(device.deviceId)
  if (!rec) return '设备尚未上报自检'
  return isOffline(device)
    ? `设备离线 · 最后自检 ${formatTimeShort(rec.recordTime)}`
    : '自检上报 ' + formatTimeShort(rec.recordTime)
}
function startedCount(device) {
  return catalogFor(deviceTypeFromId(device.deviceId)).filter(m => stateClassFor(device, m.key) === 'ok').length
}
const expanded = ref(new Set())
function toggleExpand(id) {
  const s = new Set(expanded.value)
  if (s.has(id)) s.delete(id); else s.add(id)
  expanded.value = s
}
function isExpanded(device) { return expanded.value.has(device.deviceId) }
function moduleHealthLabel(value) { return ({ HEALTHY: '模块正常', FAULT: '模块异常', UNKNOWN: '未自检' })[value] || '' }
function powerStatusLabel(value) { return ({ LOW_BATTERY: '低电量', NORMAL: '电量正常', NO_BATTERY_DATA: '未上报电量' })[value] || '' }
</script>

<template>
  <div class="view">
    <header class="topbar"><h2>设备管理</h2><small>状态监控 · 远程控制 · 轨迹 · 电子围栏 · 上次刷新 {{ formatTimeShort(lastRefreshedAt) }}</small></header>
    <section class="devices-layout">
      <div class="device-column">
        <div v-if="deviceRows.length" class="device-grid">
          <article v-for="device in deviceRows" :key="device.deviceId" class="panel device-card" :class="{ danger: device.sos || !device.online || device.stale }">
          <div class="card-head"><h3>{{ device.displayId }}</h3><span :class="device.online && !device.stale ? 'online' : 'offline'">{{ device.online ? (device.stale ? '数据滞后' : '在线') : '离线' }}</span></div>
          <p>最后消息 {{ formatTimeShort(device.lastSeenAt) }}</p>
          <p class="device-data-state" :class="{ 'device-data-state--warn': device.stale || !device.online }">{{ device.dataState }}</p>
          <p v-if="device.moduleHealth || device.powerStatus || device.activeTasks?.length" class="device-operational-state">
            <span v-if="device.moduleHealth" :class="{ 'device-operational-state--warn': device.moduleHealth === 'FAULT' }">{{ moduleHealthLabel(device.moduleHealth) }}</span>
            <span v-if="device.powerStatus" :class="{ 'device-operational-state--warn': device.powerStatus === 'LOW_BATTERY' }">{{ powerStatusLabel(device.powerStatus) }}{{ device.battery != null ? ` ${device.battery}%` : '' }}</span>
            <span v-if="device.activeTasks?.length">在途任务 {{ device.activeTasks.length }} 项</span>
          </p>
          <p>心率 {{ device.heartRate ?? '--' }} · 血氧 {{ device.spo2 ?? '--' }}% · 方向 {{ device.heading ?? '--' }}° · 温度 {{ device.temperature ?? '--' }}℃</p>
          <p>位置 {{ device.latitude != null ? device.latitude.toFixed(4) + ', ' + device.longitude.toFixed(4) : '未定位' }}</p>
          <b v-if="device.sos" class="badge-sos">SOS 求救待处理</b>
          <b v-else-if="device.vision" class="badge-vision">疑似受困人员待确认</b>
          <b v-else-if="device.alerts?.length" class="badge-alert">{{ device.alerts.join('、') }}</b>

          <button type="button" class="selfcheck-toggle" @click="toggleExpand(device.deviceId)">
            <span class="sc-toggle-title">全部模块自检</span>
            <span class="sc-toggle-summary" :class="{ 'sc-summary--off': isOffline(device) }">
              <template v-if="isOffline(device)">设备已离线</template>
              <template v-else>已启动 {{ startedCount(device) }}/{{ catalogFor(deviceTypeFromId(device.deviceId)).length }}</template>
              <i class="sc-caret">{{ isExpanded(device) ? '▲' : '▼' }}</i>
            </span>
          </button>

          <div v-if="isExpanded(device)" class="module-catalog" :class="{ 'module-catalog--off': isOffline(device) }">
            <div class="mc-head">
              <span>模块清单（共 {{ catalogFor(deviceTypeFromId(device.deviceId)).length }} 项）</span>
              <small>{{ headNoteFor(device) }}</small>
            </div>
            <div v-for="m in catalogFor(deviceTypeFromId(device.deviceId))" :key="m.key" class="mc-item" :class="'sc-item--' + stateClassFor(device, m.key)">
              <div class="mc-main">
                <span class="mc-label">{{ m.label }}</span>
                <span class="mc-desc">{{ m.desc }}</span>
              </div>
              <span class="mc-status">{{ statusTextFor(device, m.key) }}</span>
            </div>
            <p class="mc-foot">模块清单按设备类型区分。设备离线时模块状态仅代表最后一次自检快照，不代表当前状态。</p>
          </div>

          <AiActionButton kind="DEVICE" :subject-id="device.deviceId" label="AI设备诊断" compact />
          <div class="controls">
            <template v-if="deviceTypeFromId(device.deviceId) === 'VEST'">
              <button :disabled="!device.online" @click="sendCommand(device.deviceId, 'WARNING_LIGHT_ON')">警示灯开</button>
              <button :disabled="!device.online" @click="sendCommand(device.deviceId, 'WARNING_LIGHT_OFF')">警示灯关</button>
            </template>
            <template v-else>
              <button :disabled="!device.online" @click="sendCommand(device.deviceId, 'WARNING_LIGHT_ON')">警示灯开</button>
              <button :disabled="!device.online" @click="sendCommand(device.deviceId, 'WARNING_LIGHT_OFF')">警示灯关</button>
              <button :disabled="!device.online" @click="sendCommand(device.deviceId, 'HEADLAMP_ON')">头灯开</button>
              <button :disabled="!device.online" @click="sendCommand(device.deviceId, 'HEADLAMP_OFF')">头灯关</button>
              <button :disabled="!device.online" @click="sendCommand(device.deviceId, 'HEADLAMP_AUTO')">头灯自动</button>
            </template>
          </div>
          <small v-if="commandState[device.deviceId]">命令：{{ commandState[device.deviceId] }}</small>
          </article>
        </div>
        <p v-else class="panel empty">尚未收到设备上报。请确认头盔已联网、MQTT 配置无误，并已发送有效 GPS 数据。</p>
      </div>
      <article class="panel track-panel">
        <div class="panel-head"><h3>轨迹</h3><div class="track-panel-actions"><AiActionButton kind="TRACK" :subject-id="selectedTrackDevice" label="AI解释轨迹" compact/><button class="link-btn" @click="loadTrack">刷新</button></div></div>
        <div class="track-tools">
          <select v-model="selectedTrackDevice" :disabled="!deviceRows.length"><option v-if="!deviceRows.length" value="">暂无设备</option><option v-for="device in deviceRows" :key="device.deviceId" :value="device.deviceId">{{ device.displayId }}</option></select>
          <select v-model.number="trackHours"><option :value="1">近 1 小时</option><option :value="3">近 3 小时</option><option :value="6">近 6 小时</option></select>
          <span>{{ trackPoints.length }} 个点</span>
        </div>
        <div class="track-playback-controls" aria-label="轨迹回放控制">
          <button :disabled="trackPoints.length < 2" @click="toggleTrackPlayback">{{ playbackButtonLabel }}</button>
          <input v-model.number="playbackProgress" :disabled="!trackPoints.length" type="range" min="0" :max="Math.max(trackPoints.length - 1, 0)" step="1" aria-label="轨迹回放进度">
          <select :value="trackPlaybackSpeed" :disabled="trackPoints.length < 2" aria-label="轨迹回放速度" @change="setTrackPlaybackSpeed($event.target.value)"><option :value="0.5">0.5×</option><option :value="1">1×</option><option :value="2">2×</option><option :value="4">4×</option></select>
          <span>{{ playbackTrackPoint ? formatTimeShort(playbackTrackPoint.reportedAt) : '等待轨迹点' }}</span>
        </div>
        <div class="track-visual">
          <TrackMap :points="trackPoints" :playback-point="playbackTrackPoint" :follow="trackPlaybackRunning" :height="290" />
          <div v-if="!trackSummary.count" class="track-empty"><span class="track-empty-icon">⌁</span><strong>暂无轨迹点</strong><small>设备上报 GPS 后，轨迹会在这里按时间绘制</small></div>
          <div v-else class="track-legend"><span><i class="legend-start"></i>起点</span><span><i class="legend-end"></i>终点</span></div>
        </div>
        <div class="track-footer"><span v-if="trackSummary.count">{{ formatTimeShort(trackSummary.startAt) }} → {{ formatTimeShort(trackSummary.endAt) }} · 约 {{ formatTrackDistance(trackSummary.distanceM) }} · {{ trackSummary.durationMin }} 分钟</span><span v-else>轨迹图会同步到态势总览地图</span><span>有效 {{ trackQuality.accepted }} 点 · 缺口 {{ trackSummary.gapCount }} · 合并 {{ trackQuality.merged }} · 过滤 {{ trackQuality.filtered }}</span></div>
        <p v-if="trackRejectedSummary" class="track-quality-note">{{ trackRejectedSummary }}</p>
      </article>
    </section>
    <section class="device-summary-grid" aria-label="设备运行摘要">
      <article class="panel summary-card">
        <div class="panel-head"><div><span class="summary-kicker">运行概览</span><h3>设备状态摘要</h3></div><span class="summary-time">实时</span></div>
        <div class="summary-metrics">
          <div><strong>{{ onlineCount }}</strong><span>新鲜在线</span></div>
          <div><strong>{{ staleCount }}</strong><span>数据滞后</span></div>
          <div><strong>{{ gpsCount }}</strong><span>已定位</span></div>
          <div><strong :class="{ 'summary-danger': sosCount }">{{ sosCount }}</strong><span>SOS 待处理</span></div>
        </div>
      </article>
      <article class="panel summary-card summary-guidance">
        <div class="panel-head"><div><span class="summary-kicker">指挥提示</span><h3>下一步建议</h3></div><span class="summary-dot" :class="{ danger: sosCount || staleCount || !onlineCount }"></span></div>
        <p>{{ healthSummary }}</p>
        <div class="summary-links"><span>数据来源：设备心跳 · GPS · MQTT</span><span>更新时间：{{ formatTimeShort(lastRefreshedAt) }}</span></div>
      </article>
    </section>
    <EquipmentBindingPanel />
  </div>
</template>

<style scoped>
.device-operational-state{display:flex;flex-wrap:wrap;gap:5px;margin:5px 0;color:#4e799f;font-size:11px}.device-operational-state span{padding:2px 6px;border:1px solid #d9e8f5;border-radius:999px;background:#f7fbff;white-space:nowrap}.device-operational-state--warn{border-color:#f3d2a2!important;background:#fff9ef!important;color:#b56b1d!important}
.track-panel-actions{display:flex;align-items:center;gap:7px}.track-playback-controls{display:grid;grid-template-columns:auto minmax(80px,1fr) auto auto;align-items:center;gap:8px;margin-top:9px;padding:8px 10px;border:1px solid #e0eaf4;border-radius:10px;background:#f8fbff}.track-playback-controls button{padding:5px 10px;border:0;border-radius:7px;background:var(--ui-blue);color:#fff;font-size:11px;cursor:pointer}.track-playback-controls button:disabled{opacity:.45;cursor:not-allowed}.track-playback-controls input{min-width:0;accent-color:var(--ui-blue)}.track-playback-controls select{padding:4px 6px;border:1px solid #d9e4f2;border-radius:7px;background:#fff;color:#465f79;font-size:11px}.track-playback-controls span{min-width:105px;color:#7d91a5;font-size:11px;text-align:right}.track-quality-note{margin:7px 0 0;color:#b06b28;font-size:10px;line-height:1.45}
.track-visual{position:relative;margin-top:14px}.track-empty{position:absolute;inset:0;display:grid;place-content:center;justify-items:center;gap:6px;color:#8da1b3;text-align:center;background:rgba(255,255,255,.72);border:1px solid #dce9f5;border-radius:13px}.track-empty-icon{display:grid;place-items:center;width:42px;height:42px;border-radius:50%;background:#e7f1fc;color:#4e8de2;font-size:26px}.track-empty strong{color:#5c7890;font-size:14px}.track-empty small{font-size:11px}.track-legend{position:absolute;right:12px;bottom:10px;display:flex;gap:12px;padding:6px 9px;border:1px solid rgba(213,228,241,.85);border-radius:8px;background:rgba(255,255,255,.88);color:#7c93a7;font-size:10px}.track-legend span{display:inline-flex;align-items:center;gap:4px}.track-legend i{width:8px;height:8px;border-radius:50%}.legend-start{background:#2fb282}.legend-end{background:#ee6e76}.track-footer{display:flex;justify-content:space-between;gap:8px;margin-top:10px;color:#8298aa;font-size:11px}.device-summary-grid{display:grid;grid-template-columns:minmax(0,1fr) minmax(320px,380px);gap:16px;padding:0 18px 18px;background:var(--ui-bg)}
.summary-card{min-height:132px;padding:15px 17px}
.summary-kicker{display:block;margin-bottom:3px;color:#7d9abb;font-size:10px;letter-spacing:.12em;font-weight:700;text-transform:uppercase}
.summary-time{padding:4px 8px;border-radius:999px;background:#edf7ff;color:#4d91d9;font-size:10px}
.summary-metrics{display:grid;grid-template-columns:repeat(4,minmax(0,1fr));gap:8px;margin-top:14px}
.summary-metrics div{display:flex;align-items:baseline;gap:7px;min-width:0;padding:8px 10px;border:1px solid #e2ecf5;border-radius:9px;background:#f8fbff}
.summary-metrics strong{color:#286cc8;font-size:19px;font-variant-numeric:tabular-nums}.summary-metrics span{color:#8498aa;font-size:11px;white-space:nowrap}.summary-metrics .summary-danger{color:#d95d6b}
.summary-guidance{display:flex;flex-direction:column}.summary-guidance p{margin:14px 0 0;color:#526e86;font-size:12px;line-height:1.6}.summary-dot{width:9px;height:9px;border-radius:50%;background:#2bb383;box-shadow:0 0 0 5px rgba(43,179,131,.12)}.summary-dot.danger{background:#e48659;box-shadow:0 0 0 5px rgba(228,134,89,.12)}
.summary-links{display:flex;justify-content:space-between;gap:8px;margin-top:auto;padding-top:10px;color:#9aacba;font-size:10px}
@media(max-width:1100px){.device-summary-grid{grid-template-columns:1fr}.summary-guidance{min-height:112px}}
@media(max-width:620px){.summary-metrics{grid-template-columns:repeat(2,minmax(0,1fr))}.summary-links{flex-direction:column}}
@media(max-width:560px){.track-playback-controls{grid-template-columns:auto 1fr auto}.track-playback-controls span{grid-column:1/-1;text-align:left}}

/* 模块自检展开按钮与清单 */
.selfcheck-toggle{width:100%;display:flex;align-items:center;justify-content:space-between;gap:8px;margin:10px 0 0;padding:7px 10px;border:1px solid #d4e5f5;border-radius:8px;background:#f6fbff;color:#2c5a84;font-size:12px;cursor:pointer;transition:background .15s}
.selfcheck-toggle:hover{background:#edf6ff}
.sc-toggle-title{font-weight:600}
.sc-toggle-summary{display:flex;align-items:center;gap:6px;color:#3a8a5d;font-size:11px}
.sc-summary--off{color:#8d99a8}
.sc-caret{font-style:normal;color:#7d9abb}
.module-catalog{margin-top:8px;padding:10px 12px;border:1px solid #e2ecf5;border-radius:10px;background:#fbfdff}
.module-catalog--off{background:#f5f7f9}
.mc-head{display:flex;justify-content:space-between;align-items:center;margin-bottom:8px;color:#4a6a8a;font-size:12px}
.mc-head small{color:#8fa4bb;font-size:10px}
.mc-item{display:flex;align-items:center;justify-content:space-between;gap:10px;padding:6px 0;border-bottom:1px solid #eef4fa}
.mc-item:last-child{border-bottom:none}
.mc-main{display:flex;flex-direction:column;gap:2px;min-width:0}
.mc-label{color:#385a7c;font-size:12px;font-weight:500}
.mc-desc{color:#8aa0b8;font-size:10px;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}
.mc-status{font-size:11px;font-weight:600;white-space:nowrap}
.sc-item--ok .mc-status{color:#27a768}
.sc-item--fail .mc-status{color:#d95d6b}
.sc-item--off .mc-status{color:#8d99a8}
.sc-item--none .mc-status{color:#a0aec0}
.sc-item--na .mc-status{color:#9ca3af}
.mc-foot{margin-top:8px;color:#9aacba;font-size:10px;line-height:1.5}
</style>
