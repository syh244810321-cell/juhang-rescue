<script setup>
// 数据可视化专栏：心率 / 血氧 / 环境温湿度 趋势分析。
// 数据源：/devices/{deviceId}/sensor-history?hours=X（TelemetrySensorPoint）
// 不引入外部图表库，基于 SVG 手绘折线图，保持离线部署与既有主题一致。
import { computed, onMounted, onUnmounted, ref, watch } from 'vue'
import { useRescue } from '../composables/useRescue.js'

const {
  deviceRows, selectedMonitorDevice, sensorHistory, sensorHistoryFull, sensorHistoryHours,
  sensorHistoryMessage, sensorHistoryFallback, loadSensorHistory, formatTimeShort, formatTime, lastRefreshedAt,
} = useRescue()

const hoursOptions = [1, 3, 6, 12, 24]
const smartBandDevice = computed(() => deviceRows.value.find(d => d.type === 'VEST') || null)
const selectedDevice = computed(() => deviceRows.value.find(d => d.deviceId === selectedMonitorDevice.value) || null)
const displayHistory = computed(() => sensorHistory.value)
const displayDeviceId = computed(() => selectedDevice.value?.displayId || '未选择设备')
// 首屏加载态：避免数据回来前闪现“暂无数据”；组件改为 v-show 常驻后，仅初次挂载会触发拉取
const loading = ref(true)
// 历史回退时展示最近一次上报时间，让用户清楚看到的是哪段数据
const latestHistoryTime = computed(() => sensorTableRows.value[0]?.reportedAt || '')
// 采样明细表：与趋势图使用同一份接口数据，最新记录排在最前，避免“只有图没有原始数据”。
const sensorTableRows = computed(() => [...displayHistory.value]
  .filter(row => row && row.reportedAt)
  .sort((a, b) => new Date(b.reportedAt) - new Date(a.reportedAt))
  .slice(0, 100))

// 默认选中救援手环（唯一定期上报心率/血氧/温湿度的设备）
function pickDevice() {
  const target = smartBandDevice.value || deviceRows.value[0]
  if (target && selectedMonitorDevice.value !== target.deviceId) {
    selectedMonitorDevice.value = target.deviceId
  }
}

// ---------- SVG 折线图构建 ----------
const CHART_W = 660, CHART_H = 210
const PAD_L = 46, PAD_R = 18, PAD_T = 24, PAD_B = 32
const PLOT_W = CHART_W - PAD_L - PAD_R
const PLOT_H = CHART_H - PAD_T - PAD_B

function fmtTime(iso) {
  if (!iso) return ''
  const d = new Date(iso)
  if (!Number.isNaN(d.getTime())) return `${String(d.getHours()).padStart(2, '0')}:${String(d.getMinutes()).padStart(2, '0')}`
  return String(iso).slice(11, 16)
}
function fmtTick(v) { return Math.abs(v) >= 100 ? String(Math.round(v)) : v.toFixed(1) }
function fmtDayTime(iso) {
  if (!iso) return ''
  const d = new Date(iso)
  if (Number.isNaN(d.getTime())) return String(iso).slice(0, 16).replace('T', ' ')
  return `${d.getMonth() + 1}/${d.getDate()} ${String(d.getHours()).padStart(2, '0')}:${String(d.getMinutes()).padStart(2, '0')}`
}

// 「当前没数据就用历史」的逐指标判定：
// 某指标在当前所选时段内没有任何有效点（体征需 >0，环境量非 null）时，
// 该指标单独回退到 sensorHistoryFull（数据库全量历史），其余指标不受影响。
const VITAL_FIELDS = ['heartRate', 'spo2']
function validPoint(field, value) { return value != null && (VITAL_FIELDS.includes(field) ? value > 0 : true) }
function pickSeries(field) {
  const curCount = displayHistory.value.filter(p => validPoint(field, p[field])).length
  if (curCount >= 2) return { rows: displayHistory.value, fromHistory: false }
  const histCount = sensorHistoryFull.value.filter(p => validPoint(field, p[field])).length
  if (histCount > curCount) return { rows: sensorHistoryFull.value, fromHistory: true }
  return { rows: displayHistory.value, fromHistory: false }
}

function buildChart(field, opts = {}) {
  const { min = null, max = null, refLines = [], positive = false } = opts
  const series = pickSeries(field)
  let pts = series.rows
    .map((p, i) => ({ i, t: p.reportedAt, v: p[field] }))
    .filter(p => p.v != null && (positive ? p.v > 0 : true))
  // 屏幕宽度有限，原始点可能多达上千，全量画进一条 path 会让切页渲染卡顿；
  // 超过 240 个点按时间均匀抽稀，曲线形态基本不变，但 path 计算与重绘开销大幅下降。
  if (pts.length > 240) {
    const step = pts.length / 240
    const sampled = []
    for (let k = 0; k < 240; k++) sampled.push(pts[Math.floor(k * step)])
    sampled.push(pts[pts.length - 1])
    pts = sampled
  }
  let lo = min, hi = max
  if (lo == null || hi == null) {
    const vs = pts.map(p => p.v)
    const rawLo = lo != null ? lo : (vs.length ? Math.min(...vs) : 0)
    const rawHi = hi != null ? hi : (vs.length ? Math.max(...vs) : 1)
    lo = rawLo; hi = rawHi
    if (lo === hi) { lo -= 1; hi += 1 }
    const pad = (hi - lo) * 0.08
    if (min == null) lo -= pad
    if (max == null) hi += pad
  }
  const x = i => PAD_L + PLOT_W * (pts.length <= 1 ? 0.5 : i / (pts.length - 1))
  const y = v => {
    const raw = PAD_T + PLOT_H * (1 - (v - lo) / (hi - lo))
    return Math.max(PAD_T - 6, Math.min(PAD_T + PLOT_H + 6, raw))
  }
  const path = pts.map((p, idx) => `${idx === 0 ? 'M' : 'L'}${x(idx).toFixed(1)},${y(p.v).toFixed(1)}`).join(' ')
  const ticks = []
  for (let k = 0; k <= 4; k++) {
    const v = lo + (hi - lo) * k / 4
    ticks.push({ y: y(v).toFixed(1), label: fmtTick(v) })
  }
  const xLabels = []
  if (pts.length >= 2) {
    const mid = Math.floor((pts.length - 1) / 2)
    xLabels.push({ x: x(0).toFixed(1), label: fmtTime(pts[0].t) })
    xLabels.push({ x: x(mid).toFixed(1), label: fmtTime(pts[mid].t) })
    xLabels.push({ x: x(pts.length - 1).toFixed(1), label: fmtTime(pts[pts.length - 1].t) })
  }
  const refs = refLines.map(r => ({ ...r, y: y(r.value).toFixed(1) }))
  const last = pts.length ? pts[pts.length - 1] : null
  const hasData = pts.length >= 2
  const areaPath = hasData ? `${path} L${x(pts.length - 1).toFixed(1)},${(PAD_T + PLOT_H).toFixed(1)} L${PAD_L},${(PAD_T + PLOT_H).toFixed(1)} Z` : ''
  return {
    hasData,
    hasAny: pts.length > 0,
    path, areaPath, ticks, xLabels, refs, last,
    lastX: last ? x(pts.length - 1).toFixed(1) : null,
    lastY: last ? y(last.v).toFixed(1) : null,
    count: pts.length,
    fromHistory: series.fromHistory,
  }
}

function mkChart(field, cfg) { return { ...cfg, chart: buildChart(field, cfg) } }

const chartDefs = computed(() => [
  mkChart('heartRate', {
    key: 'hr', title: '心率趋势', unit: 'bpm', color: '#ff7180', positive: true,
    min: 40, max: 150,
    refLines: [
      { value: 130, label: '上限 130', color: '#ff7180' },
      { value: 50, label: '下限 50', color: '#ff7180' },
    ],
    fmt: v => Math.round(v),
  }),
  mkChart('spo2', {
    key: 'spo2', title: '血氧趋势', unit: 'Spo2 %', color: '#38d4ff', positive: true,
    min: 85, max: 100,
    refLines: [
      { value: 92, label: '预警 92', color: '#ffb86b' },
    ],
    fmt: v => Math.round(v),
  }),
  mkChart('temperature', {
    key: 'temp', title: '环境温度趋势', unit: '℃', color: '#ffb86b', positive: false,
    fmt: v => v.toFixed(1),
  }),
  mkChart('humidity', {
    key: 'hum', title: '环境湿度趋势', unit: 'RH %', color: '#62e5b7', positive: false,
    fmt: v => Math.round(v),
  }),
])

// ---------- 数据刷新 ----------
let timer = null
async function refresh() {
  await loadSensorHistory()
}
onMounted(async () => {
  pickDevice()
  await refresh()
  loading.value = false
  // 体征/环境数据变化慢，15s 轮询足够，避免高频重算重绘造成切页卡顿
  timer = setInterval(refresh, 15000)
})
onUnmounted(() => { if (timer) clearInterval(timer) })
watch(smartBandDevice, () => pickDevice())
watch(selectedMonitorDevice, () => refresh())
watch(sensorHistoryHours, () => refresh())

// ---------- 时段聚合（柱状图） ----------
function fmtBucketLabel(d) {
  const h = `${String(d.getHours()).padStart(2, '0')}时`
  const now = new Date()
  if (d.getDate() !== now.getDate() || d.getMonth() !== now.getMonth()) return `${d.getMonth() + 1}/${d.getDate()} ${h}`
  return h
}
function buildBars(field, opts = {}) {
  const { min = null, max = null, refLines = [], positive = false, maxBuckets = 12, fmt = v => Math.round(v) } = opts
  const series = pickSeries(field)
  const pts = series.rows.filter(p => p[field] != null && (positive ? p[field] > 0 : true))
  if (!pts.length) return { hasData: false, rects: [], ticks: [], refs: [], xLabels: [], fromHistory: series.fromHistory }
  const map = new Map()
  for (const p of pts) {
    const d = new Date(p.reportedAt)
    if (Number.isNaN(d.getTime())) continue
    const key = `${d.getFullYear()}-${d.getMonth()}-${d.getDate()}-${d.getHours()}`
    const b = map.get(key) || { key, sum: 0, n: 0, d }
    b.sum += p[field]
    b.n += 1
    map.set(key, b)
  }
  const list = [...map.values()].map(b => ({ label: fmtBucketLabel(b.d), value: b.sum / b.n, count: b.n })).slice(-maxBuckets)
  const n = list.length
  let lo = min, hi = max
  if (lo == null || hi == null) {
    const vs = list.map(b => b.value)
    const rawLo = lo != null ? lo : Math.min(...vs)
    const rawHi = hi != null ? hi : Math.max(...vs)
    lo = rawLo; hi = rawHi
    if (lo === hi) { lo -= 1; hi += 1 }
    if (min == null) lo -= (hi - lo) * 0.1
    if (max == null) hi += (hi - lo) * 0.1
  }
  const slot = PLOT_W / n
  const barW = slot * 0.6
  const x = i => PAD_L + slot * (i + 0.5)
  const y = v => {
    const raw = PAD_T + PLOT_H * (1 - (v - lo) / (hi - lo))
    return Math.max(PAD_T - 6, Math.min(PAD_T + PLOT_H + 6, raw))
  }
  const rects = list.map((b, i) => {
    const top = y(b.value)
    return {
      x: (x(i) - barW / 2).toFixed(1), y: top.toFixed(1),
      w: barW.toFixed(1), h: Math.max(1, PAD_T + PLOT_H - top).toFixed(1),
      label: b.label, display: fmt(b.value), count: b.count,
    }
  })
  const ticks = []
  for (let k = 0; k <= 4; k++) { const v = lo + (hi - lo) * k / 4; ticks.push({ y: y(v).toFixed(1), label: fmtTick(v) }) }
  const refs = refLines.map(r => ({ ...r, y: y(r.value).toFixed(1) }))
  const xLabels = list.map((b, i) => ({ x: x(i).toFixed(1), label: b.label }))
  return { hasData: true, rects, ticks, refs, xLabels, lo, hi, fromHistory: series.fromHistory }
}
function mkBars(field, cfg) { return { ...cfg, chart: buildBars(field, cfg) } }
const barDefs = computed(() => [
  mkBars('heartRate', {
    key: 'hr', title: '心率（每小时平均）', unit: 'bpm', color: '#ff7180', positive: true,
    fmt: v => Math.round(v),
  }),
  mkBars('spo2', {
    key: 'spo2', title: '血氧（每小时平均）', unit: '%', color: '#38d4ff', positive: true,
  }),
  mkBars('temperature', {
    key: 'temp', title: '环境温度（每小时平均）', unit: '℃', color: '#ffb86b',
    fmt: v => v.toFixed(1),
  }),
  mkBars('humidity', {
    key: 'hum', title: '环境湿度（每小时平均）', unit: '%', color: '#62e5b7',
  }),
])
// 是否处于「部分指标回退」：整页回退由 sensorHistoryFallback 提示，这里只提示局部回退
const hasPartialHistory = computed(() => !sensorHistoryFallback.value &&
  (chartDefs.value.some(c => c.chart.fromHistory) || barDefs.value.some(b => b.chart.fromHistory)))
</script>

<template>
  <div class="view">
    <header class="topbar">
      <div class="topbar-title">
        <h2>数据可视化</h2>
        <small>救援手环体征 · 环境温湿度 · 趋势分析</small>
      </div>
      <div class="topbar-actions">
        <span class="viz-device" v-if="selectedDevice" :title="selectedDevice.deviceId">{{ selectedDevice.typeLabel || '救援手环' }} · {{ selectedDevice.displayId }}</span>
        <label class="viz-ctl">
          <span>时段</span>
          <select v-model.number="sensorHistoryHours" class="viz-select">
            <option v-for="h in hoursOptions" :key="h" :value="h">近 {{ h }} 小时</option>
          </select>
        </label>
        <small>刷新 {{ formatTimeShort(lastRefreshedAt) }}</small>
      </div>
    </header>

    <!-- 历史回退提示：当前所选时段无新数据，已展示数据库中的历史记录 -->
    <div v-if="sensorHistoryFallback" class="viz-fallback">
      <span class="viz-fallback-dot"></span>
      当前设备未上报新数据，已展示数据库中的历史记录（最近一次上报：{{ latestHistoryTime ? formatTime(latestHistoryTime) : '未知' }}）
    </div>
    <!-- 局部回退提示：某个指标当前没有上报（心率/血氧常见），该指标单独用历史数据显示 -->
    <div v-else-if="hasPartialHistory" class="viz-fallback">
      <span class="viz-fallback-dot"></span>
      部分指标当前无上报（标有「历史」的图），已单独回退展示数据库中的历史数据；其余指标仍为当前数据。
    </div>

    <!-- 趋势图表 -->
    <section class="viz-grid">
      <article v-for="c in chartDefs" :key="c.key" class="viz-card">
        <div class="viz-head">
          <div class="viz-head-main">
            <h3>{{ c.title }}<span v-if="c.chart.fromHistory" class="viz-hist">历史</span></h3>
            <b v-if="c.chart.last" class="viz-now">{{ c.fmt(c.chart.last.v) }}<i>{{ c.unit }}</i></b>
          </div>
          <span class="viz-unit">{{ c.unit }}</span>
        </div>
        <svg v-if="c.chart.hasData" :viewBox="`0 0 ${CHART_W} ${CHART_H}`" class="viz-svg">
          <line v-for="t in c.chart.ticks" :key="'g' + t.y" :x1="PAD_L" :y1="t.y" :x2="CHART_W - PAD_R" :y2="t.y" class="viz-grid" />
          <text v-for="t in c.chart.ticks" :key="'l' + t.y" :x="PAD_L - 8" :y="Number(t.y) + 3.5" class="viz-ylabel" text-anchor="end">{{ t.label }}</text>
          <defs>
            <linearGradient :id="`grad-${c.key}`" x1="0" y1="0" x2="0" y2="1">
              <stop offset="0" :stop-color="c.color" stop-opacity=".26" />
              <stop offset="1" :stop-color="c.color" stop-opacity="0" />
            </linearGradient>
          </defs>
          <g v-for="(r, i) in c.chart.refs" :key="'r' + i">
            <line :x1="PAD_L" :y1="r.y" :x2="CHART_W - PAD_R" :y2="r.y" class="viz-ref" :style="{ stroke: r.color }" />
            <text :x="CHART_W - PAD_R" :y="Number(r.y) - 4" class="viz-ref-label" :style="{ fill: r.color }" text-anchor="end">{{ r.label }}</text>
          </g>
          <path v-if="c.chart.areaPath" :d="c.chart.areaPath" class="viz-area" :fill="`url(#grad-${c.key})`" />
          <path :d="c.chart.path" class="viz-line" :style="{ stroke: c.color }" fill="none" />
          <circle v-if="c.chart.last" :cx="c.chart.lastX" :cy="c.chart.lastY" r="3.5" class="viz-dot" :style="{ fill: c.color }" />
          <text v-if="c.chart.last" :x="c.chart.lastX" :y="Number(c.chart.lastY) - 9" class="viz-value" :style="{ fill: c.color }" text-anchor="middle">{{ c.fmt(c.chart.last.v) }}</text>
          <text v-for="xl in c.chart.xLabels" :key="'x' + xl.x" :x="xl.x" :y="CHART_H - 9" class="viz-xlabel" text-anchor="middle">{{ xl.label }}</text>
        </svg>
        <p v-else class="viz-empty">{{ loading ? '正在加载体征数据…' : (sensorHistoryMessage || (c.chart.hasAny ? '数据点不足，暂无法绘制' : '该设备暂无体征数据')) }}</p>
        <small v-if="c.chart.last" class="viz-foot">{{ c.chart.fromHistory ? '历史数据' : '当前时段' }} · 共 {{ c.chart.count }} 个采样点 · 最新 {{ c.chart.fromHistory ? fmtDayTime(c.chart.last.t) : fmtTime(c.chart.last.t) }}</small>
      </article>
    </section>

    <!-- 时段聚合（柱状图） -->
    <section class="viz-grid">
      <article v-for="b in barDefs" :key="'bar-' + b.key" class="viz-card">
        <div class="viz-head">
          <h3>{{ b.title }}<span v-if="b.chart.fromHistory" class="viz-hist">历史</span></h3>
          <span class="viz-unit">{{ b.unit }}</span>
        </div>
        <svg v-if="b.chart.hasData" :viewBox="`0 0 ${CHART_W} ${CHART_H}`" class="viz-svg">
          <line v-for="t in b.chart.ticks" :key="'g' + t.y" :x1="PAD_L" :y1="t.y" :x2="CHART_W - PAD_R" :y2="t.y" class="viz-grid" />
          <text v-for="t in b.chart.ticks" :key="'l' + t.y" :x="PAD_L - 8" :y="Number(t.y) + 3.5" class="viz-ylabel" text-anchor="end">{{ t.label }}</text>
          <g v-for="(r, i) in b.chart.refs" :key="'r' + i">
            <line :x1="PAD_L" :y1="r.y" :x2="CHART_W - PAD_R" :y2="r.y" class="viz-ref" :style="{ stroke: r.color }" />
            <text :x="CHART_W - PAD_R" :y="Number(r.y) - 4" class="viz-ref-label" :style="{ fill: r.color }" text-anchor="end">{{ r.label }}</text>
          </g>
          <rect v-for="(r, i) in b.chart.rects" :key="'b' + i" :x="r.x" :y="r.y" :width="r.w" :height="r.h" rx="4" class="viz-bar" :style="{ fill: b.color }" />
          <text v-for="(r, i) in b.chart.rects" :key="'v' + i" :x="Number(r.x) + Number(r.w) / 2" :y="Math.max(16, Number(r.y) - 5)" class="viz-bar-value" text-anchor="middle">{{ r.display }}</text>
          <text v-for="xl in b.chart.xLabels" :key="'x' + xl.x" :x="xl.x" :y="CHART_H - 9" class="viz-xlabel" text-anchor="middle">{{ xl.label }}</text>
        </svg>
        <p v-else class="viz-empty">{{ loading ? '正在加载体征数据…' : (sensorHistoryMessage || '暂无聚合数据') }}</p>
        <small v-if="b.chart.hasData" class="viz-foot">{{ b.chart.fromHistory ? '历史数据' : '当前时段' }} · 按小时平均 · 最近 {{ b.chart.rects.length }} 个时段</small>
      </article>
    </section>

    <!-- 原始采样明细：用于核对图表依据，也方便导出/截图给老师查看。 -->
    <section class="sensor-table-card">
      <div class="viz-head">
        <div>
          <h3>传感器采样明细</h3>
          <small class="viz-foot">{{ displayDeviceId }} · 最新记录在前 · 最多显示 100 条</small>
        </div>
        <span class="viz-unit">{{ sensorTableRows.length }} 条</span>
      </div>
      <div class="sensor-table-wrap">
        <table class="sensor-table">
          <thead>
            <tr>
              <th>上报时间</th>
              <th>心率<br><small>bpm</small></th>
              <th>血氧<br><small>%</small></th>
              <th>温度<br><small>℃</small></th>
              <th>湿度<br><small>%RH</small></th>
            </tr>
          </thead>
          <tbody>
            <tr v-for="row in sensorTableRows" :key="`${row.reportedAt}-${row.heartRate}-${row.spo2}`">
              <td>{{ formatTime(row.reportedAt) }}</td>
              <td :class="{ 'value-warn': row.heartRate != null && (row.heartRate < 50 || row.heartRate > 130) }">{{ row.heartRate ?? '—' }}</td>
              <td :class="{ 'value-warn': row.spo2 != null && row.spo2 < 92 }">{{ row.spo2 ?? '—' }}</td>
              <td>{{ row.temperature == null ? '—' : Number(row.temperature).toFixed(1) }}</td>
              <td>{{ row.humidity == null ? '—' : Number(row.humidity).toFixed(1) }}</td>
            </tr>
            <tr v-if="!sensorTableRows.length">
              <td colspan="5" class="viz-empty table-empty">{{ sensorHistoryMessage || '暂无采样明细；设备接入并上报后会显示在这里。' }}</td>
            </tr>
          </tbody>
        </table>
      </div>
    </section>
  </div>
</template>

<style scoped>
.topbar-title{display:flex;flex-direction:column;gap:2px}
.topbar-title h2{margin:0}
.topbar-title small{color:#7d8ca5}
.topbar-actions{display:flex;align-items:center;gap:12px;flex-wrap:wrap}
.viz-device{font-size:12px;color:#4a5c72;background:#f2f6fb;border:1px solid #e0e8f2;border-radius:6px;padding:5px 10px;white-space:nowrap}
.viz-ctl{display:flex;align-items:center;gap:6px;font-size:12px;color:#9db9c8}
.viz-select{border:1px solid #28516b;border-radius:6px;background:#102b3d;color:#e8f0f7;font:inherit;padding:5px 8px;font-size:12px}
.viz-select:focus{outline:none;border-color:#54d8ff}
.viz-grid{display:grid;grid-template-columns:repeat(2,minmax(300px,1fr));gap:12px;padding:14px;align-items:start}
.viz-card{border:1px solid #1f465f;border-radius:10px;background:#0c2435;padding:12px;display:flex;flex-direction:column;gap:6px}
.viz-head{display:flex;justify-content:space-between;align-items:baseline}
.viz-head h3{margin:0;font-size:14px;color:#55d8ff}
.viz-unit{font-size:11px;color:#8eb0c4}
.viz-hist{margin-left:6px;padding:1px 6px;border-radius:999px;font-size:10px;font-weight:700;vertical-align:middle;background:#fff4e5;border:1px solid #f3c98b;color:#b5791f;white-space:nowrap}
.viz-svg{width:100%;height:220px;display:block}
.viz-grid line.viz-grid{stroke:#1f465f;stroke-width:1}
.viz-grid text.viz-ylabel{fill:#8eb0c4;font-size:10px}
.viz-grid line.viz-ref{stroke-dasharray:4 3;stroke-width:1;opacity:.8}
.viz-grid text.viz-ref-label{font-size:10px}
.viz-grid path.viz-line{stroke-width:2;fill:none}
.viz-grid circle.viz-dot{stroke:#0c2435;stroke-width:1.5}
.viz-grid text.viz-value{font-size:11px;font-weight:700}
.viz-grid text.viz-xlabel{fill:#8eb0c4;font-size:10px}
.viz-empty{font-size:13px;color:#8eb0c4;text-align:center;padding:28px 0}
.viz-foot{font-size:11px;color:#8eb0c4}
.viz-bar{opacity:.9}
.viz-bar-value{fill:#e8f0f7;font-size:10px;font-weight:600}
/* ===== 精致增强：渐变面积 · 脉冲点 · 卡片描边 · 当前值 ===== */
.viz-card{position:relative;transition:box-shadow .2s ease,transform .2s ease}
.viz-card::before{content:"";position:absolute;left:12px;right:12px;top:0;height:2px;border-radius:0 0 3px 3px;background:linear-gradient(90deg,#38d4ff,#3f74f6);opacity:.6}
.viz-card:hover{transform:translateY(-2px);box-shadow:0 16px 34px rgba(37,117,170,.16)}
.viz-area{stroke:none}
.viz-head-main{display:flex;flex-direction:column;gap:3px}
.viz-now{font-size:22px;font-weight:800;color:var(--ui-text,#1d2c49);line-height:1;font-variant-numeric:tabular-nums}
.viz-now i{font-size:11px;font-weight:600;font-style:normal;color:#8494a9;margin-left:3px}
.viz-grid circle.viz-dot{animation:dotPulse 1.6s ease-in-out infinite}
@keyframes dotPulse{0%,100%{opacity:1}50%{opacity:.45}}
.viz-grid text.viz-ref-label{font-weight:700;paint-order:stroke;stroke:#fff;stroke-width:3px;stroke-linejoin:round}
@media (prefers-reduced-motion:reduce){.viz-card:hover{transform:none}.viz-grid circle.viz-dot{animation:none}}
.sensor-table-card{margin:0 14px 14px;border:1px solid #1f465f;border-radius:10px;background:#0c2435;padding:12px}
.sensor-table-wrap{overflow:auto;margin-top:10px;border:1px solid #1f465f;border-radius:8px}
.sensor-table{width:100%;min-width:620px;border-collapse:collapse;color:#c6dce8;font-size:12px}
.sensor-table th,.sensor-table td{padding:8px 10px;border-bottom:1px solid #1f465f;text-align:center;white-space:nowrap}
.sensor-table th{background:#102b3d;color:#8ad4f2;font-weight:600;line-height:1.25}
.sensor-table th:first-child,.sensor-table td:first-child{text-align:left}
.sensor-table tr:last-child td{border-bottom:0}
.sensor-table small{font-size:10px;color:#6f93a6;font-weight:400}
.value-warn{color:#ff9aa4;font-weight:700}
.table-empty{padding:22px 0!important}
.viz-fallback{display:flex;align-items:center;gap:8px;margin:0 14px;padding:10px 14px;border-radius:10px;background:rgba(255,244,229,.9);border:1px solid #f3c98b;color:#8a5a16;font-size:13px;box-shadow:0 6px 16px rgba(180,120,20,.1)}
.viz-fallback-dot{width:8px;height:8px;border-radius:50%;background:#f0a93b;flex:0 0 auto;animation:pulseDot 1.4s ease-in-out infinite}
@keyframes pulseDot{0%,100%{opacity:.4}50%{opacity:1}}
@media(max-width:900px){.viz-grid{grid-template-columns:1fr}}

/* 与首页统一的浅色玻璃数据层；图表仍使用轻量 SVG，不增加图表库体积。 */
.view>.topbar{background:rgba(255,255,255,.78);border-bottom:1px solid rgba(184,221,245,.74);color:#1d2c49;backdrop-filter:blur(16px) saturate(135%)}
.view>.topbar h2{color:#1d2c49}.view>.topbar small{color:#7d8ca5}
.viz-ctl{color:#65758d}.viz-select{border-color:#d8e4f3;background:#fff;color:#35526f}.viz-select:disabled{opacity:.7;cursor:not-allowed}
.viz-grid{padding:14px;background:transparent}.viz-card,.sensor-table-card{border-color:rgba(255,255,255,.86);border-radius:15px;background:rgba(255,255,255,.7);box-shadow:0 12px 28px rgba(37,117,170,.08),inset 0 1px 0 rgba(255,255,255,.72);backdrop-filter:blur(14px) saturate(130%)}.viz-head h3{color:#1d2c49}.viz-unit,.viz-foot{color:#8494a9}.viz-grid line.viz-grid{stroke:#dce8f3}.viz-grid text.viz-ylabel,.viz-grid text.viz-xlabel{fill:#7d8fa5}.viz-grid circle.viz-dot{stroke:#fff}.viz-bar-value{fill:#35526f}.viz-empty{color:#8192a8}.sensor-table-wrap{border-color:#dce7f4}.sensor-table{color:#47617c}.sensor-table th,.sensor-table td{border-bottom-color:#e5edf5}.sensor-table th{background:#eef6ff;color:#416d9c}.sensor-table small{color:#8da0b3}.sensor-table-card{margin-bottom:18px}
</style>
