// 炬航指挥平台共享逻辑（useRescue 组合式函数）
// 所有页面状态/请求/地图/命令/围栏/事件/调度等集中在此，
// 各视图组件 import { useRescue } 取用，避免共享单文件巨石。
import { computed, ref } from 'vue'
import { loadAmap, standardBasemap } from '../utils/amap.js'
import { monitorMapLoading, withMapDeadline } from '../utils/mapLoading.js'
import { lookupMapPlaces, lookupMapDistrict, mapLocation } from '../utils/mapSearch.js'
import { getSessionToken } from './useAuth.js'
import { getDemoData } from './demoData.js'
import { gcjToWgs as sharedGcjToWgs, wgsToGcj as sharedWgsToGcj } from '../utils/coordinates.js'
import { fenceRegion, regionFence } from '../utils/taskRegion.js'
import { validPosition } from '../utils/gisCoordinates.js'

const apiBase = import.meta.env.VITE_API_BASE || `${window.location.origin}/api`
// 演示数据必须由构建时开关和 URL 双重开启，正式包默认不注入本地演示数据。
const demoMode = import.meta.env.VITE_DEMO_DATA === 'true'
  && typeof window !== 'undefined'
  && new URLSearchParams(window.location.search).get('demo') === '1'

// ---------- 导航 ----------
const view = ref('overview')
// GIS selection only prepares the existing task form; it never sends a command itself.
const mapDestinationDraft = ref(null)
const viewingAreaFenceId = ref(null)
const mapRegionMessage = ref('')
const mapRegionSaving = ref(false)
const activeMapArea = computed(() => geofences.value.find(fence => String(fence.id) === String(viewingAreaFenceId.value ?? missionAreaFenceId.value ?? missionContext.value.areaFenceId) && fenceRegion(fence)) || null)

async function saveMapRegion(name, bounds) {
  const payload = regionFence(name, bounds)
  mapRegionSaving.value = true; mapRegionMessage.value = ''
  try {
    const saved = demoMode ? { ...payload, id: 'demo-area-' + Date.now(), pointsJson: JSON.stringify(payload.points) }
      : await request('/geofences', { method: 'POST', headers: { 'content-type': 'application/json' }, body: JSON.stringify(payload) })
    geofences.value = [...geofences.value, saved]
    missionAreaFenceId.value = saved.id; viewingAreaFenceId.value = saved.id
    if (demoMode) try { window.sessionStorage.setItem('juhang-demo-task-areas', JSON.stringify({ areas: geofences.value.filter(fence => String(fence.id).startsWith('demo-area-')), selected: saved.id })) } catch { throw new Error('演示区域已加入当前页面，但浏览器拒绝保存会话；刷新后不会保留。') }
    mapRegionMessage.value = demoMode ? '区域已保存在本地演示中；未写入真实后台。下发任务时可关联此区域。' : '区域已保存到后台；已选入任务草稿，确认下发任务时保存关联。'
    return saved
  } finally { mapRegionSaving.value = false }
}
function showTaskRegion(task) {
  const fence = geofences.value.find(item => String(item.id) === String(task.areaFenceId))
  if (!fenceRegion(fence)) { mapRegionMessage.value = '此任务没有可用区域，或关联区域已删除。请重新设置任务范围。'; return false }
  viewingAreaFenceId.value = fence.id; view.value = 'screen'; return true
}
const navItems = [
  { key: 'overview', label: '态势总览', icon: '◎' },
  { key: 'screen', label: '救援大屏', icon: '▣' },
  { key: 'mission', label: '任务管理', icon: '🗂' },
  { key: 'events', label: '事件处置', icon: '⚠' },
  { key: 'devices', label: '设备管理', icon: '◉' },
  { key: 'components', label: '元件清单', icon: '▦' },
  { key: 'dataviz', label: '数据可视化', icon: '▥' },
  { key: 'camera', label: '现场影像', icon: '▤' },
  { key: 'comm', label: '通讯指挥', icon: '✉' },
  { key: 'calls', label: '音视频会议', icon: '◌' },
  { key: 'ai-records', label: 'AI记录', icon: '✦' },
  { key: 'accounts', label: '账号管理', icon: '◎' },
]

// ---------- 数据 ----------
const devices = ref([])
const presence = ref([])
const operationalDevices = ref([])
const events = ref([])
const selectedTimelineEventId = ref(null)
const eventTimeline = ref([])
const eventTimelineLoading = ref(false)
const eventTimelineMessage = ref('')
const selectedEvidenceEventId = ref(null)
const eventEvidence = ref([])
const eventEvidenceLoading = ref(false)
const eventEvidenceMessage = ref('')
const eventEvidenceUpdatingId = ref(null)
const geofences = ref([])
const dispatches = ref([])
const guidances = ref([])
const snapshots = ref([])
const cameras = ref([])
const rescueTasks = ref([])        // 搜救任务（救援地点下发时自动记录，可在「搜救任务」结算）
const selfChecks = ref([])         // 设备模块自检（sheb 表）：最近 100 条上线自检记录
const deviceTypeFilter = ref('ALL')  // 设备类型筛选：ALL / HELMET / VEST（救援手环）
const missionContext = ref({ missionType: null, scenario: null, constraints: null, detectTargets: null, areaFenceId: null, updatedAt: null })
const missionDraft = ref({ missionType: '搜救', scenario: '', constraints: '', detectTargets: ['person', 'cat', 'dog'] })
const missionDirty = ref(false)
const missionSaving = ref(false)
const missionMessage = ref('')
const missionAreaFenceId = ref(null)
const eventDraft = ref({ deviceId: '', severity: 'HIGH', summary: '', latitude: '', longitude: '' })
const dispatchDraft = ref({ title: '', details: '', priority: 'HIGH', assignedDeviceId: '', eventId: null })
const guidanceDraft = ref({ deviceId: '', content: '', eventId: null })
const fenceDraft = ref({ name: '', type: 'DANGER', shapeType: 'CIRCLE', latitude: '', longitude: '', radiusMeters: 100, points: [], active: true })
const districtQuery = ref('')
const districtImport = ref('')
const searchResults = ref([])
const placeSearching = ref(false), placeSearchMessage = ref(''), placeSearchFailed = ref(false)
const districtSearching = ref(false), districtSearchMessage = ref(''), districtSearchFailed = ref(false)
let placeSearchController, districtSearchController, placeSearchEpoch = 0, districtSearchEpoch = 0
const selectedTrackDevice = ref('')
const selectedCameraId = ref('')
const trackHours = ref(6)
const trackPoints = ref([])
const trackRejectedPoints = ref([])
// 缺口数按「抽稀前」的原始序列统计：抽稀会把停驻段折叠成一个点，不能让它折叠出的时间间隔被误读成数据断档。
const trackGapCount = ref(0)
const trackPlaybackIndex = ref(0)
const trackPlaybackSpeed = ref(1)
const trackPlaybackRunning = ref(false)
const commandState = ref({})
const commandMessage = ref('')
const cameraBusy = ref(false)
const cameraState = ref('')
const drawingFence = ref(false)
const message = ref('正在连接指挥后台…')
const mapReady = ref(false)
const mapLoadError = ref('')
// Memory only: manual permission survives view switches, never a reload/logout.
const mapOnlineAllowed = ref(false)
const selectedMapEventId = ref(null)
const selectedMapFenceIds = ref([])
// 演示数据与地图渲染分离：优先加载真实 GIS 底图，仅在地图服务未配置或加载失败时回退业务对象面板。
const mapFallbackMode = ref(false)
// GIS 图层由态势总览的浮岛控制，真实地图与本地演示地图共用同一组状态。
// 「历史轨迹」默认关闭：二维地图常态只显示设备位置，轨迹只在「有进行中任务/派遣」或人工勾选时出现，
// 避免把设备日常的定位平移误读成任务路线（联动逻辑见 syncMissionTrackLayer）。
const mapLayers = ref({ devices: true, destinations: true, geofences: true, tracks: false, events: true })
const lastRefreshedAt = ref(null)
// 数据可视化与元件清单的共享状态。默认保留本地兜底，后端尚未迁移时页面仍可打开。
const selectedMonitorDevice = ref('')
const sensorHistory = ref([])
// 数据库全量历史（hours=-1）。当前时段里某个指标没有任何有效读数时，
// 该指标单独回退到这里的数据（例：设备在线只报温湿度，心率为 0）。
const sensorHistoryFull = ref([])
const sensorHistoryHours = ref(6)
const sensorHistoryMessage = ref('')
// 是否为“当前时段无数据、回退展示数据库历史”模式，供界面提示
const sensorHistoryFallback = ref(false)
const moduleCatalog = ref({ VEST: [], HELMET: [] })
const selfCheckByDevice = computed(() => {
  const map = {}
  for (const rec of selfChecks.value || []) {
    if (!rec || !rec.deviceId) continue
    const existing = map[rec.deviceId]
    if (!existing || new Date(rec.recordTime) > new Date(existing.recordTime)) {
      map[rec.deviceId] = rec
    }
  }
  return map
})

let map; let AMap; let timer
let mapLoadEpoch = 0
let stopMapLoading
let loadingMap = false
// 仅在用户主动从事件列表请求定位时移动视角，避免每轮数据刷新抢走人工浏览的位置。
let pendingMapFocus = false
let mouseTool = null
let tempCircle = null
let searchMarker = null
let districtPreview = null
const markers = new Map()
const destMarkers = new Map()
const convertedPositions = new Map()
const fenceCircles = new Map()
const fencePolygons = new Map()
let trackLine
let trackStartMarker = null
let trackEndMarker = null
let trackPlaybackMarker = null
let trackPlaybackTimer = null
const eventMarkers = new Map()

const presenceById = computed(() => Object.fromEntries(presence.value.map(item => [item.deviceId, item])))
const operationalById = computed(() => Object.fromEntries(operationalDevices.value.map(item => [item.deviceId, item])))
const TERMINAL_EVENT_STATUSES = new Set(['RESOLVED', 'FALSE_ALARM', 'CANCELLED'])
function isEventTerminal(status) { return TERMINAL_EVENT_STATUSES.has(status) }
const deviceRows = computed(() => {
  const ids = new Set([...devices.value.map(d => d.deviceId), ...presence.value.map(p => p.deviceId), ...operationalDevices.value.map(d => d.deviceId)])
  // Camera nodes have their own image/heartbeat page, not wearable sensors.
  return [...ids].filter(id => !/^camera[_-]/i.test(id)).map(id => {
    const operational = operationalById.value[id]
    const device = { ...(devices.value.find(d => d.deviceId === id) || { deviceId: id }), ...(operational || {}) }
    const online = operational ? operational.connectivityStatus === 'ONLINE' : presenceById.value[id]?.status === 'ONLINE'
    const openEvent = (type) => events.value.some(event => event.deviceId === id && event.type === type && !isEventTerminal(event.status))
    const sos = openEvent('SOS')
    const vision = openEvent('VISION')
    const lastSeenAt = operational?.lastSeenAt || presenceById.value[id]?.lastSeenAt
    const telemetryTime = operational?.lastTelemetryAt || device.timestamp || device.reportedAt
    const telemetryMs = telemetryTime ? new Date(telemetryTime).getTime() : NaN
    const ageSeconds = operational ? operational.telemetryAgeSeconds : Number.isFinite(telemetryMs) ? Math.max(0, Math.floor((Date.now() - telemetryMs) / 1000)) : null
    const stale = operational ? operational.dataFreshness !== 'FRESH' : ageSeconds == null || ageSeconds > 60
    const dataState = operational
      ? operational.dataFreshness === 'NO_TELEMETRY' ? '尚未收到遥测数据（心跳与遥测独立）' : operational.dataFreshness === 'STALE' ? `${online ? '心跳在线 · ' : ''}遥测滞后 · ${formatAge(ageSeconds)} 未更新` : `遥测正常 · ${formatAge(ageSeconds)} 更新`
      : ageSeconds == null ? '尚未收到有效遥测' : !online ? `离线 · 最后遥测 ${formatAge(ageSeconds)}` : stale ? `数据滞后 · ${formatAge(ageSeconds)} 未更新` : `数据正常 · ${formatAge(ageSeconds)} 更新`
    return { ...device, displayId: deviceDisplayId(id), online, sos, vision, lastSeenAt, ageSeconds, stale, dataState }
  })
})

// ---------- 设备类型（救援头盔 / 救援手环 抽象）----------
// 平台同时接入救援头盔(helmet_*)与救援手环。手环的历史设备 ID 前缀为 clothes_* / vest_*，
// 该前缀是后端与固件的既有契约（固件按 clothes_01 轮询上报），不可更改；界面显示层统一映射为 smart-band-*。
// 设备类型由 deviceId 前缀派生，并以后端 device_presence.deviceType 为准、缺失时回退到前缀推断。
const DEVICE_TYPES = {
  HELMET: { key: 'HELMET', label: '救援头盔', short: '#' },
  VEST: { key: 'VEST', label: '救援手环', short: 'V' },
}
// 设备 ID 的对外显示名：clothes_01 / vest_01 → smart-band-01。
// ⚠️ 仅用于界面展示；接口路径、MQTT 主题与固件轮询必须继续使用真实 deviceId（如 clothes_01）。
function deviceDisplayId(id) {
  if (id == null || id === '') return ''
  const s = String(id)
  const m = s.match(/^(?:clothes|vest)[_-](.+)$/i)
  return m ? `smart-band-${m[1]}` : s
}
function deviceTypeFromId(id) {
  if (!id) return 'HELMET'
  const l = String(id).toLowerCase()
  // clothes_* 为救援手环的历史设备 ID 前缀，勿删：固件按该 ID 上报
  if (l.startsWith('clothes') || l.startsWith('vest')) return 'VEST'
  return 'HELMET'
}
function deviceTypeLabel(type) { return (DEVICE_TYPES[type] || DEVICE_TYPES.HELMET).label }
function deviceTypeShort(type) { return (DEVICE_TYPES[type] || DEVICE_TYPES.HELMET).short }
// 给每个设备行补上 type/typeLabel，便于前端按类型筛选与展示。
const deviceRowsWithType = computed(() => deviceRows.value.map(row => {
  const type = row.deviceType || presenceById.value[row.deviceId]?.deviceType || deviceTypeFromId(row.deviceId)
  return { ...row, displayId: deviceDisplayId(row.deviceId), type, typeLabel: deviceTypeLabel(type) }
}))
// 按设备类型筛选（全部 / 救援头盔 / 救援手环），用于通讯指挥等页面的目标设备选择。
const filteredDeviceRows = computed(() => {
  if (deviceTypeFilter.value === 'ALL') return deviceRowsWithType.value
  return deviceRowsWithType.value.filter(d => d.type === deviceTypeFilter.value)
})

const openEvents = computed(() => events.value.filter(e => !isEventTerminal(e.status)))
const sosEvents = computed(() => openEvents.value.filter(e => e.type === 'SOS'))
const criticalEvents = computed(() => openEvents.value
  .filter(e => e.type === 'SOS' || e.severity === 'CRITICAL')
  .sort((a, b) => new Date(b.occurredAt) - new Date(a.occurredAt)))
const detectionEvents = computed(() => events.value.filter(e => e.type === 'VISION').sort((a, b) => new Date(b.occurredAt) - new Date(a.occurredAt)))
const activeGeofences = computed(() => geofences.value.filter(g => g.active))
const selectedCamera = computed(() => cameras.value.find(camera => camera.cameraId === selectedCameraId.value) || null)
const dispatchColumns = computed(() => [
  { status: 'PENDING', label: '待处理', items: dispatches.value.filter(t => t.status === 'PENDING'), advance: 'IN_PROGRESS', action: '开始' },
  { status: 'IN_PROGRESS', label: '进行中', items: dispatches.value.filter(t => t.status === 'IN_PROGRESS'), advance: 'DONE', action: '完成' },
  { status: 'DONE', label: '已完成', items: dispatches.value.filter(t => t.status === 'DONE') }
])
const selectedMapEvent = computed(() => events.value.find(event => event.id === selectedMapEventId.value) || null)
const selectedMapDispatches = computed(() => selectedMapEventId.value == null ? [] : dispatches.value.filter(task => task.eventId === selectedMapEventId.value))
const chatMessages = computed(() => [...guidances.value].reverse())
const trackSummary = computed(() => ({ ...summarizeTrack(trackPoints.value), gapCount: trackGapCount.value }))
const trackQuality = computed(() => {
  const rejected = trackRejectedPoints.value
  // 「静止抖动合并」是正常停驻数据的压缩，不是脏点，与真正的异常点分开统计，避免误读成数据质量差。
  const merged = rejected.filter(point => point.reason === '静止抖动合并').length
  return { accepted: trackPoints.value.length, rejected: rejected.length, merged, filtered: rejected.length - merged }
})
const playbackTrackPoint = computed(() => trackPoints.value[trackPlaybackIndex.value] || null)
const trackEventPoints = computed(() => {
  if (!trackPoints.value.length) return []
  const startMs = new Date(trackPoints.value[0].reportedAt).getTime()
  const endMs = new Date(trackPoints.value[trackPoints.value.length - 1].reportedAt).getTime()
  return events.value.filter(event => {
    const eventMs = new Date(event.occurredAt).getTime()
    return event.deviceId === selectedTrackDevice.value && event.latitude != null && event.longitude != null &&
      (event.latitude !== 0 || event.longitude !== 0) && eventMs >= startMs && eventMs <= endMs
  })
})
const targetLabelMap = { person: '人', cat: '猫', dog: '狗' }
const missionTargetOptions = Object.keys(targetLabelMap)
const missionTargetsLabel = computed(() => {
  const dt = missionContext.value.detectTargets
  if (dt === null || dt === undefined) return '未设置（默认全识别）'
  if (!dt.length) return '不识别'
  return dt.map(t => targetLabelMap[t] || t).join('、')
})
const recentAlerts = computed(() => {
  const alerts = []
  for (const e of [...events.value].sort((a, b) => new Date(b.occurredAt) - new Date(a.occurredAt)).slice(0, 8)) {
    alerts.push({ time: e.occurredAt, text: `${e.type === 'SOS' ? 'SOS求救' : e.type === 'VISION' ? '摄像头识别' : '事件'} · ${deviceDisplayId(e.deviceId)} · ${e.summary || ''}`, severity: e.type === 'SOS' ? 'danger' : 'warn' })
  }
  return alerts
})

// 已从 PROJECT_FACTS.md、固件驱动、实物和队友交接信息核对过的型号。
// 仍未交付完整料号的项目保留“待确认”，不把传感器类别误写成具体型号。
const verifiedModuleModels = {
  HELMET: {
    gps: 'CT511N 4G + GNSS 开发板',
    camera: 'GOOUUU ESP32-S3-CAM V1.5',
    gyroscope: 'MPU6050',
    lightSensor: 'BH1750',
    warningLight: 'WS2812B 灯带（前 4 颗） / 5V COB 头灯 + N-MOSFET',
  },
  VEST: {
    controller: 'ESP32-S3 DevKitM-1',
    tempHumiditySensor: 'DHT11',
    heartRateSpo2Sensor: 'MAX30102',
    batteryModule: '待确认（救援手环电量检测模块）',
    geomagneticSensor: 'QMC5883 电子罗盘地磁模块',
    gps: 'DX-CT511N-B GPS',
    warningLight: 'WS2812B RGB 灯带',
  },
}

const defaultModuleCatalog = {
  VEST: [
    { key: 'controller', label: '主控板', desc: '救援手环数据采集与通信主控', model: verifiedModuleModels.VEST.controller },
    { key: 'tempHumiditySensor', label: '温湿度传感器', desc: '采集环境温度与湿度', model: verifiedModuleModels.VEST.tempHumiditySensor },
    { key: 'heartRateSpo2Sensor', label: '心率血氧传感器', desc: '采集心率与血氧', model: verifiedModuleModels.VEST.heartRateSpo2Sensor },
    { key: 'batteryModule', label: '电量检测模块', desc: '采集电池电压 / 电量', model: verifiedModuleModels.VEST.batteryModule },
    { key: 'geomagneticSensor', label: '电子罗盘 / 地磁', desc: '采集方向与航向角', model: verifiedModuleModels.VEST.geomagneticSensor },
    { key: 'gps', label: 'GPS 定位', desc: '卫星定位与授时', model: verifiedModuleModels.VEST.gps },
    { key: 'warningLight', label: '警示灯', desc: '声光警示 / 状态指示', model: verifiedModuleModels.VEST.warningLight },
  ],
  HELMET: [
    { key: 'gps', label: 'GPS 定位', desc: '卫星定位与授时', model: verifiedModuleModels.HELMET.gps },
    { key: 'camera', label: '摄像头', desc: '现场影像采集', model: verifiedModuleModels.HELMET.camera },
    { key: 'gyroscope', label: '陀螺仪', desc: '姿态 / 跌倒检测', model: verifiedModuleModels.HELMET.gyroscope },
    { key: 'lightSensor', label: '光敏传感器', desc: '环境光照采集', model: verifiedModuleModels.HELMET.lightSensor },
    { key: 'warningLight', label: '警示灯', desc: '声光警示 / 状态指示', model: verifiedModuleModels.HELMET.warningLight },
  ],
}

// ---------- 请求 ----------
async function request(path, options = {}) {
  // Demo-only branches handle supported interactions locally. Never fall through
  // to live APIs for an unsupported action, even if a backend is running.
  if (demoMode) throw new Error('演示模式不可执行此操作；不会请求真实后台。请在真实模式下另行验收。')
  const headers = new Headers(options.headers || {})
  const token = getSessionToken()
  if (token) headers.set('Authorization', `Bearer ${token}`)
  const response = await fetch(`${apiBase}${path}`, { ...options, headers })
  if (!response.ok) {
    let detail = ''
    try {
      const contentType = response.headers.get('content-type') || ''
      if (contentType.includes('application/json')) detail = (await response.json())?.message || ''
      else detail = (await response.text()).trim()
    } catch (_) { /* 使用下面的稳定兜底文案 */ }
    throw new Error(detail || `请求失败 (${response.status})`)
  }
  if (response.status === 204) return null
  return response.json()
}

function normalizeModuleCatalog(items) {
  const next = { VEST: [], HELMET: [] }
  for (const item of Array.isArray(items) ? items : []) {
    const type = String(item.deviceType || item.type || '').toUpperCase()
    if (type !== 'VEST' && type !== 'HELMET') continue
    const key = item.moduleKey || item.key
    next[type].push({
      key,
      label: item.label || key,
      desc: item.description || item.desc || '',
      model: item.model || item.moduleModel || item.specification || verifiedModuleModels[type]?.[key] || '待确认',
      imageUrl: item.imageUrl || item.image_url || '',
    })
  }
  return next
}

async function loadModuleCatalog() {
  if (demoMode) {
    // 演示模式：使用构建期兜底清单，不请求后台（request() 在演示模式下会主动拒绝）。
    moduleCatalog.value = structuredClone(defaultModuleCatalog)
    return moduleCatalog.value
  }
  try {
    const result = await request('/module-catalog')
    const normalized = normalizeModuleCatalog(result)
    moduleCatalog.value = normalized.VEST.length || normalized.HELMET.length ? normalized : structuredClone(defaultModuleCatalog)
  } catch (_) {
    moduleCatalog.value = structuredClone(defaultModuleCatalog)
  }
  return moduleCatalog.value
}

// 演示模式的体征/环境序列：按设备与时段过滤，并把演示原生字段 recordedAt
// 归一化成与后端一致的 reportedAt（趋势图、柱状图、采样明细表都依赖该字段）。
function demoSensorRows(deviceId, hours) {
  const since = hours > 0 ? Date.now() - hours * 60 * 60 * 1000 : null
  return (getDemoData().sensorHistory || [])
    .filter(row => row.deviceId === deviceId)
    .map(row => ({ ...row, reportedAt: row.reportedAt || row.recordedAt }))
    .filter(row => Number.isFinite(new Date(row.reportedAt).getTime()) && (!since || new Date(row.reportedAt).getTime() >= since))
    .sort((a, b) => new Date(a.reportedAt) - new Date(b.reportedAt))
}

function applyDemoData() {
  const data = getDemoData()
  devices.value = data.devices
  presence.value = data.presence
  operationalDevices.value = []
  events.value = data.events
  geofences.value = data.geofences
  dispatches.value = data.dispatches
  guidances.value = data.guidances
  cameras.value = data.cameras
  snapshots.value = data.snapshots
  rescueTasks.value = data.rescueTasks
  selfChecks.value = data.selfChecks
  // 演示体征序列：按设备 + 时段过滤后再写入，不能把全设备的原始数组直接塞给图表
  // （原始数组字段是 recordedAt，且混了 4 台设备，会让趋势图/明细表对不上）。
  selectedMonitorDevice.value = 'vest_01'
  sensorHistory.value = demoSensorRows('vest_01', sensorHistoryHours.value)
  sensorHistoryFallback.value = false
  sensorHistoryMessage.value = ''
  setTrackPoints(data.trackPoints)
  missionContext.value = data.missionContext
  missionDraft.value = {
    missionType: data.missionContext.missionType,
    scenario: data.missionContext.scenario,
    constraints: data.missionContext.constraints,
    detectTargets: [...data.missionContext.detectTargets],
  }
  missionAreaFenceId.value = data.missionContext.areaFenceId
  if (demoMode) try {
    const stored = JSON.parse(window.sessionStorage.getItem('juhang-demo-task-areas') || 'null')
    const savedAreas = Array.isArray(stored?.areas) ? stored.areas.filter(fence => String(fence.id).startsWith('demo-area-') && fenceRegion(fence)).slice(-30) : []
    geofences.value.push(...savedAreas)
    if (savedAreas.some(fence => fence.id === stored.selected)) { missionAreaFenceId.value = stored.selected; viewingAreaFenceId.value = stored.selected }
  } catch { /* Malformed local demo storage cannot grant network/device permissions. */ }
  missionDirty.value = false
  moduleCatalog.value = structuredClone(defaultModuleCatalog)
  selectedCameraId.value = data.cameras[0]?.cameraId || ''
  syncDeviceSelections()
  syncCameraSelection()
  lastRefreshedAt.value = new Date().toISOString()
  message.value = `已连接：${deviceRows.value.filter(item => item.online).length}/${deviceRows.value.length} 台设备在线 · 演示数据`
}

function catalogFor(type) { return moduleCatalog.value[String(type || '').toUpperCase()] || [] }

async function addModule(type, payload) {
  const deviceType = String(type || '').toUpperCase()
  const body = { deviceType, moduleKey: payload.key || payload.moduleKey || payload.label, label: payload.label, description: payload.desc || payload.description || '' }
  if (demoMode) {
    const list = moduleCatalog.value[deviceType] || []
    if (list.some(item => item.key === body.moduleKey)) return { ok: false, msg: '该元件已存在' }
    moduleCatalog.value = { ...moduleCatalog.value, [deviceType]: [...list, { key: body.moduleKey, label: body.label, desc: body.description, model: verifiedModuleModels[deviceType]?.[body.moduleKey] || '待确认', imageUrl: '' }] }
    return { ok: true, msg: '元件已添加（演示，仅本地）' }
  }
  try {
    await request('/module-catalog', { method: 'POST', headers: { 'content-type': 'application/json' }, body: JSON.stringify(body) })
    await loadModuleCatalog()
    return { ok: true, msg: '元件已添加' }
  } catch (error) {
    return { ok: false, msg: `添加失败：${error.message}` }
  }
}

async function removeModule(type, key) {
  const deviceType = String(type || '').toUpperCase()
  if (demoMode) {
    const list = moduleCatalog.value[deviceType] || []
    moduleCatalog.value = { ...moduleCatalog.value, [deviceType]: list.filter(item => item.key !== key) }
    return { ok: true, msg: '元件已删除（演示，仅本地）' }
  }
  try {
    await request(`/module-catalog/${encodeURIComponent(type)}/${encodeURIComponent(key)}`, { method: 'DELETE' })
    await loadModuleCatalog()
    return { ok: true, msg: '元件已删除' }
  } catch (error) {
    return { ok: false, msg: `删除失败：${error.message}` }
  }
}

async function loadSensorHistory() {
  const deviceId = selectedMonitorDevice.value || deviceRows.value.find(item => item.type === 'VEST')?.deviceId || deviceRows.value[0]?.deviceId
  if (!deviceId) { sensorHistory.value = []; sensorHistoryFull.value = []; sensorHistoryMessage.value = '暂无可分析设备'; sensorHistoryFallback.value = false; return [] }
  selectedMonitorDevice.value = deviceId
  if (demoMode) {
    // 演示模式：直接使用内存演示序列，不落真实接口（request() 在演示模式下会主动拒绝）。
    const demoRows = demoSensorRows(deviceId, sensorHistoryHours.value)
    sensorHistory.value = demoRows
    sensorHistoryFull.value = demoRows
    sensorHistoryFallback.value = false
    sensorHistoryMessage.value = demoRows.length ? '' : '该设备在演示数据中没有体征采样记录'
    return sensorHistory.value
  }
  try {
    const hours = sensorHistoryHours.value
    let data = await request(`/devices/${encodeURIComponent(deviceId)}/sensor-history?hours=${hours}`)
    // 按“单个指标”判定当前时段有没有有效读数，而不是“任意一种有就算有”。
    // 设备在线但未佩戴时常见形态是 hr=0 / spo2=0 而温湿度照常上报：
    // 旧口径会被温湿度掩盖，导致心率/血氧两张图空白，故逐指标判定。
    // 规则：体征（心率/血氧）必须 > 0；环境量（温度/湿度）只要非 null。
    const vitalFields = ['heartRate', 'spo2']
    const scalarFields = ['temperature', 'humidity']
    const allFields = [...vitalFields, ...scalarFields]
    const validOf = (field, value) => value != null && (vitalFields.includes(field) ? value > 0 : true)
    const hasField = (records, field) => records.some(r => validOf(field, r[field]))
    const hasValid = (records) => allFields.some(f => hasField(records, f))
    const missingFields = (records) => allFields.filter(f => !hasField(records, f))

    if ((!data.length || !hasValid(data)) && hours > 0) {
      // 当前时段整体没有任何有效读数：整页回退展示数据库历史（保留原行为）
      const all = await request(`/devices/${encodeURIComponent(deviceId)}/sensor-history?hours=-1`)
      if (all.length && hasValid(all)) {
        sensorHistory.value = all
        sensorHistoryFull.value = all
        sensorHistoryFallback.value = true
        sensorHistoryMessage.value = ''
        return sensorHistory.value
      }
    }
    // 只有部分指标缺读数（例：只报温湿度）：取回全量历史，供缺数据的那几张图单独回退
    const gaps = hours > 0 ? missingFields(data) : []
    if (gaps.length) {
      const all = await request(`/devices/${encodeURIComponent(deviceId)}/sensor-history?hours=-1`).catch(() => [])
      sensorHistoryFull.value = all.length && gaps.some(f => hasField(all, f)) ? all : []
    } else {
      sensorHistoryFull.value = []
    }
    sensorHistory.value = data
    sensorHistoryFallback.value = false
    sensorHistoryMessage.value = data.length ? '' : '该设备暂无体征数据'
  } catch (error) {
    sensorHistory.value = []
    sensorHistoryFull.value = []
    sensorHistoryFallback.value = false
    sensorHistoryMessage.value = `数据读取失败：${error.message}`
  }
  return sensorHistory.value
}

function syncMission(context) {
  missionContext.value = context
  if (!missionDirty.value) {
    const type = context.missionType || '搜救'
    const defaultScenario = context.scenario || ''
    const defaultConstraints = context.constraints || ''
    // null means backend default (all targets); the form must show that state
    // explicitly instead of looking like "none selected".
    const defaultTargets = context.detectTargets == null ? [...missionTargetOptions] : [...context.detectTargets]
    const defaultAreaFenceId = context.areaFenceId ?? null
    if (type !== missionDraft.value.missionType || defaultScenario !== missionDraft.value.scenario || defaultConstraints !== missionDraft.value.constraints || defaultAreaFenceId !== missionAreaFenceId.value || JSON.stringify(defaultTargets) !== JSON.stringify(missionDraft.value.detectTargets)) {
      missionDraft.value = { missionType: type, scenario: defaultScenario, constraints: defaultConstraints, detectTargets: defaultTargets }
      missionAreaFenceId.value = defaultAreaFenceId
    }
  }
}

async function refresh() {
  if (demoMode) {
    // 演示模式：数据全部来自内存，不做真实刷新，避免覆盖本地演示交互结果。
    lastRefreshedAt.value = new Date().toISOString()
    message.value = `已连接：${deviceRows.value.filter(item => item.online).length}/${deviceRows.value.length} 台设备在线 · 演示数据`
    return
  }
  try {
    const [latest, devicePresence, deviceOperational, recentEvents, currentMission, activeFences, activeDispatches, recentGuidance, cameraList, rescueTaskList] = await Promise.all([
      request('/devices/latest'), request('/devices/presence'), request('/devices/operational').catch(() => []), request('/events'), request('/mission-context'), request('/geofences'), request('/dispatches'), request('/guidance'), request('/cameras'), request('/rescue-tasks')
    ])
    devices.value = latest; presence.value = devicePresence; operationalDevices.value = deviceOperational; events.value = recentEvents; geofences.value = activeFences; dispatches.value = activeDispatches; guidances.value = recentGuidance; cameras.value = cameraList; rescueTasks.value = rescueTaskList; syncMission(currentMission)
    selfChecks.value = await request('/sheb')   // 模块自检记录（设备上线后各模块是否启动）
    syncDeviceSelections(); syncCameraSelection(); await loadCameraSnapshots()
    lastRefreshedAt.value = new Date().toISOString()
    message.value = `已连接：${deviceRows.value.filter(item => item.online).length}/${deviceRows.value.length} 台设备在线`
    if (map && AMap) renderMarkers()
    await refreshNavTargets()   // 同步各设备导航目的地，供地图绘制「目的地」标记
    await syncMissionTrackLayer()   // 有进行中任务/派遣时自动把轨迹作为「任务路线」显示，结束后收回
  } catch (error) { message.value = `连接异常：${error.message}` }
}

function syncDeviceSelections() {
  const ids = deviceRows.value.map(device => device.deviceId)
  const fallback = ids[0] || ''
  if (!ids.includes(selectedTrackDevice.value)) selectedTrackDevice.value = fallback
  if (!ids.includes(eventDraft.value.deviceId)) eventDraft.value.deviceId = fallback
  if (!ids.includes(dispatchDraft.value.assignedDeviceId)) dispatchDraft.value.assignedDeviceId = fallback
  if (!ids.includes(guidanceDraft.value.deviceId)) guidanceDraft.value.deviceId = fallback
}
function syncCameraSelection() {
  if (!cameras.value.some(camera => camera.cameraId === selectedCameraId.value)) selectedCameraId.value = cameras.value[0]?.cameraId || ''
}
async function loadCameraSnapshots() {
  if (!selectedCamera.value) { snapshots.value = []; return }
  if (demoMode) {
    // 演示模式：按当前摄像头从演示快照里取，切摄像头不再抛错。
    const cameraId = selectedCamera.value.cameraId
    snapshots.value = getDemoData().snapshots.filter(item => item.cameraId === cameraId)
    return
  }
  try {
    snapshots.value = await request(`/cameras/helmets/${selectedCamera.value.helmetId}/snapshots`)
  } catch (error) { snapshots.value = []; commandMessage.value = `快照读取失败：${error.message}` }
}

// ---------- 坐标互转（本地，与高德同源，无配额，正反互为逆）----------
function gcjToWgs(lng, lat) {
  const a = 6378245.0, ee = 0.00669342162296594323
  const outOfChina = (x, y) => x < 72.004 || x > 137.8347 || y < 0.8293 || y > 55.8271
  function transformLat(x, y) { let r = -100 + 2 * x + 3 * y + 0.2 * y * y + 0.1 * x * y + 0.2 * Math.sqrt(Math.abs(x)); r += (20 * Math.sin(6 * x * Math.PI) + 20 * Math.sin(2 * x * Math.PI)) * 2 / 3; r += (20 * Math.sin(y * Math.PI) + 40 * Math.sin(y / 3 * Math.PI)) * 2 / 3; r += (160 * Math.sin(y / 12 * Math.PI) + 320 * Math.sin(y * Math.PI / 30)) * 2 / 3; return r }
  function transformLng(x, y) { let r = 300 + x + 2 * y + 0.1 * x * x + 0.1 * x * y + 0.1 * Math.sqrt(Math.abs(x)); r += (20 * Math.sin(6 * x * Math.PI) + 20 * Math.sin(2 * x * Math.PI)) * 2 / 3; r += (20 * Math.sin(x * Math.PI) + 40 * Math.sin(x / 3 * Math.PI)) * 2 / 3; r += (150 * Math.sin(x / 12 * Math.PI) + 300 * Math.sin(x / 30 * Math.PI)) * 2 / 3; return r }
  if (outOfChina(lng, lat)) return { lng, lat }
  let dLat = transformLat(lng - 105.0, lat - 35.0)
  let dLng = transformLng(lng - 105.0, lat - 35.0)
  const radLat = lat / 180.0 * Math.PI
  let magic = Math.sin(radLat); magic = 1 - ee * magic * magic
  const sqrtMagic = Math.sqrt(magic)
  dLat = (dLat * 180.0) / ((a * (1 - ee)) / (magic * sqrtMagic) * Math.PI)
  dLng = (dLng * 180.0) / (a / sqrtMagic * Math.cos(radLat) * Math.PI)
  return { lng: 2 * lng - (lng + dLng), lat: 2 * lat - (lat + dLat) }
}
function wgsToGcj(lng, lat) {
  const a = 6378245.0, ee = 0.00669342162296594323
  const outOfChina = (x, y) => x < 72.004 || x > 137.8347 || y < 0.8293 || y > 55.8271
  function transformLat(x, y) { let r = -100 + 2 * x + 3 * y + 0.2 * y * y + 0.1 * x * y + 0.2 * Math.sqrt(Math.abs(x)); r += (20 * Math.sin(6 * x * Math.PI) + 20 * Math.sin(2 * x * Math.PI)) * 2 / 3; r += (20 * Math.sin(y * Math.PI) + 40 * Math.sin(y / 3 * Math.PI)) * 2 / 3; r += (160 * Math.sin(y / 12 * Math.PI) + 320 * Math.sin(y * Math.PI / 30)) * 2 / 3; return r }
  function transformLng(x, y) { let r = 300 + x + 2 * y + 0.1 * x * x + 0.1 * x * y + 0.1 * Math.sqrt(Math.abs(x)); r += (20 * Math.sin(6 * x * Math.PI) + 20 * Math.sin(2 * x * Math.PI)) * 2 / 3; r += (20 * Math.sin(x * Math.PI) + 40 * Math.sin(x / 3 * Math.PI)) * 2 / 3; r += (150 * Math.sin(x / 12 * Math.PI) + 300 * Math.sin(x / 30 * Math.PI)) * 2 / 3; return r }
  if (outOfChina(lng, lat)) return { lng, lat }
  let dLat = transformLat(lng - 105.0, lat - 35.0)
  let dLng = transformLng(lng - 105.0, lat - 35.0)
  const radLat = lat / 180.0 * Math.PI
  let magic = Math.sin(radLat); magic = 1 - ee * magic * magic
  const sqrtMagic = Math.sqrt(magic)
  dLat = (dLat * 180.0) / ((a * (1 - ee)) / (magic * sqrtMagic) * Math.PI)
  dLng = (dLng * 180.0) / (a / sqrtMagic * Math.cos(radLat) * Math.PI)
  return { lng: lng + dLng, lat: lat + dLat }
}

// ---------- 救援地点下发（导航）----------
// 保存救援目的地；当前设备接收/导航未经验证，不将 ACTIVE 作为回执。
async function sendNavigation(deviceId, payload) {
  if (demoMode) {
    // 演示模式：本地记录目的地（含地图标记与任务列表），不下发到真实设备。
    const target = {
      name: payload?.name || '演示目的地',
      address: payload?.address || '雁荡山演示区域',
      latitude: Number.isFinite(Number(payload?.latitude)) ? Number(payload.latitude) : null,
      longitude: Number.isFinite(Number(payload?.longitude)) ? Number(payload.longitude) : null,
      status: 'ACTIVE',
    }
    navTargets.value = { ...navTargets.value, [deviceId]: target }
    rescueTasks.value = [{
      id: 'demo-task-local-' + Date.now(),
      locationName: target.name,
      deviceId,
      missionType: payload?.missionType || missionDraft.value.missionType,
      scenario: payload?.scenario || missionDraft.value.scenario,
      constraints: payload?.constraints || missionDraft.value.constraints,
      detectTargets: Array.isArray(payload?.detectTargets) ? payload.detectTargets.join(',') : (missionDraft.value.detectTargets || []).join(','),
      areaFenceId: payload?.areaFenceId || missionAreaFenceId.value,
      startTime: new Date().toISOString(),
      status: 'IN_PROGRESS',
    }, ...rescueTasks.value]
    return { requestId: 'demo-nav-' + Date.now(), status: 'ACTIVE', deliveryStatus: 'SENT', ...target, missionContextUpdated: true, demo: true }
  }
  return await request(`/devices/${deviceId}/navigate`, {
    method: 'POST',
    headers: { 'content-type': 'application/json' },
    body: JSON.stringify(payload),
  })
}
// 演示模式的导航目的地（deviceId -> {name,address,latitude,longitude,status}）。
// 坐标与演示设备同处雁荡山演示区，供态势总览/救援大屏绘制「目的地」标记。
function demoNavTargets() {
  const raw = getDemoData().navTargets || {}
  const next = {}
  for (const [id, target] of Object.entries(raw)) {
    if (target && target.status === 'ACTIVE' && isFinite(parseFloat(target.latitude)) && isFinite(parseFloat(target.longitude))) {
      next[id] = { name: target.name, address: target.address, latitude: parseFloat(target.latitude), longitude: parseFloat(target.longitude), status: target.status }
    }
  }
  return next
}

// 拉取设备当前激活的导航目标（无则返回 null）
async function navigationFor(deviceId) {
  if (demoMode) return demoNavTargets()[deviceId] || null
  try { return await request(`/devices/${deviceId}/navigation`) } catch (e) { return null }
}
async function navigationAction(deviceId, action, requestId) {
  if (demoMode) {
    // 演示模式：本地更新目的地状态，不请求真实后台。
    const current = navTargets.value[deviceId]
    if (action === 'cancel') {
      if (current) navTargets.value = { ...navTargets.value, [deviceId]: { ...current, status: 'CANCELLED' } }
      return { requestId: requestId || 'demo-nav-' + Date.now(), status: 'CANCELLED', deliveryStatus: 'SENT', demo: true }
    }
    return { requestId: requestId || 'demo-nav-' + Date.now(), status: 'ACTIVE', deliveryStatus: 'SENT', demo: true }
  }
  return request(`/devices/${encodeURIComponent(deviceId)}/navigation/${action}`, {
    method: 'POST', headers: { 'content-type': 'application/json' }, body: JSON.stringify({ requestId }),
  })
}
// 各设备当前导航目标（deviceId -> {name,address,latitude,longitude,status}），供地图绘制「目的地」标记。
// 经纬度为 GCJ-02，与 AMap 一致，绘制时无需再 wgsToGcj 转换。
const navTargets = ref({})
async function refreshNavTargets() {
  if (demoMode) { navTargets.value = demoNavTargets(); return }
  const ids = deviceRowsWithType.value.map(d => d.deviceId)
  const next = {}
  await Promise.all(ids.map(async id => {
    try {
      const t = await request(`/devices/${id}/navigation`)
      if (t && t.status === 'ACTIVE' && isFinite(parseFloat(t.latitude)) && isFinite(parseFloat(t.longitude))) {
        next[id] = { name: t.name, address: t.address, latitude: parseFloat(t.latitude), longitude: parseFloat(t.longitude), status: t.status }
      }
    } catch (e) { /* 单台失败不影响其他 */ }
  }))
  navTargets.value = next
}

// ---------- 二维地图的「任务路线」联动 ----------
// 设计口径：大屏二维地图常态只显示设备位置；一旦出现「进行中」的任务/派遣，
// 自动打开历史轨迹图层并切到该设备，把轨迹作为「任务路线」呈现；任务结束后自动收回。
// 只看 24 小时内的任务：库里存在长期挂在 IN_PROGRESS 的历史任务，若不设窗口会把轨迹永久钉在屏上。
const MISSION_TASK_WINDOW_MS = 24 * 60 * 60 * 1000
const activeMissionDeviceId = computed(() => {
  const dispatch = dispatches.value.find(task => task.status === 'PENDING' || task.status === 'IN_PROGRESS')
  if (dispatch?.assignedDeviceId) return dispatch.assignedDeviceId
  const navigating = Object.entries(navTargets.value).find(([, target]) => target?.status === 'ACTIVE')
  if (navigating) return navigating[0]
  const task = rescueTasks.value.find(item => item.status === 'IN_PROGRESS' && !item.endTime &&
    new Date(item.startTime || 0).getTime() > Date.now() - MISSION_TASK_WINDOW_MS)
  return task?.deviceId || ''
})
const missionTrackActive = ref(false)
// 只回收「本函数自动打开」的那一次；用户手动勾选的图层不受任务结束影响。
let missionTrackAutoOpened = false
async function syncMissionTrackLayer() {
  const deviceId = activeMissionDeviceId.value
  if (deviceId) {
    missionTrackActive.value = true
    if (missionTrackAutoOpened) return
    missionTrackAutoOpened = true
    mapLayers.value = { ...mapLayers.value, tracks: true }
    const switched = selectedTrackDevice.value !== deviceId && deviceRows.value.some(row => row.deviceId === deviceId)
    if (switched) {
      // 切换设备时 App.vue 的 watch(selectedTrackDevice) 会自己拉轨迹，这里不重复请求。
      selectedTrackDevice.value = deviceId
    } else {
      await loadTrack()
    }
    // refresh() 里本函数排在 renderMarkers() 之后，不补一次渲染的话轨迹要等下一轮（3 秒）才出现。
    if (map && AMap) await renderMarkers()
    return
  }
  missionTrackActive.value = false
  if (!missionTrackAutoOpened) return
  missionTrackAutoOpened = false
  mapLayers.value = { ...mapLayers.value, tracks: false }
  setTrackPoints([])
  resetTrackPlayback()
  if (map && AMap) await renderOverlays()
}

// ---------- 搜救任务（救援地点下发时自动记录）----------
async function finishRescueTask(id) {
  if (demoMode) {
    rescueTasks.value = rescueTasks.value.map(task => String(task.id) === String(id) ? { ...task, status: 'FINISHED', endTime: new Date().toISOString() } : task)
    return { ok: true, demo: true }
  }
  return await request(`/rescue-tasks/${id}/finish`, { method: 'PATCH' })
}
async function deleteRescueTask(id) {
  if (demoMode) {
    rescueTasks.value = rescueTasks.value.filter(task => String(task.id) !== String(id))
    return { ok: true, demo: true }
  }
  return await request(`/rescue-tasks/${id}`, { method: 'DELETE' })
}

// ---------- 地图 ----------
function convertRawPosition(longitude, latitude) {
  const g = sharedWgsToGcj(longitude, latitude)
  return Promise.resolve([g.lng, g.lat])
}
// 设备实时点位：数据库里存的是设备上报的**原始 WGS-84**（后端 telemetry 链路不做坐标转换），
// 而 AMap 底图是 GCJ-02，必须先转换，否则整个点位会系统性偏移（本地实测约 500 米、方向西北）。
// ⚠️ 这里原先用 AMap.convertFrom 做转换，但它走的是高德「Web 服务」接口，
//    本项目用的是「Web端(JS API)」Key，实测被拒：
//      {"info":"USERKEY_PLAT_NOMATCH","infocode":"10009","status":"0"}
//    而旧代码的回调在失败时**静默回退到原始经纬度**（result.info !== 'ok' → [row.longitude, row.latitude]），
//    于是等于把 WGS-84 直接画在了 GCJ-02 底图上 → 看着“偏到学校边上去了”。
//    现改用与围栏/轨迹/事件同一个本地算法（utils/coordinates.js）：无网络、无配额、无 key 权限要求，与高德同源。
function convertGpsPosition(row) {
  const cacheKey = `${row.longitude},${row.latitude}`
  const cached = convertedPositions.get(row.deviceId)
  if (cached?.cacheKey === cacheKey) return Promise.resolve(cached.position)
  const g = sharedWgsToGcj(Number(row.longitude), Number(row.latitude))
  const position = [g.lng, g.lat]
  convertedPositions.set(row.deviceId, { cacheKey, position })
  return Promise.resolve(position)
}
async function loadMap() {
  if (!document.getElementById('map')) return
  if (map || loadingMap) return
  loadingMap = true
  mapLoadError.value = ''
  const amapKey = String(import.meta.env.VITE_AMAP_KEY || '').trim()
  if (!amapKey) {
    mapFallbackMode.value = true
    loadingMap = false
    mapLoadError.value = '未配置高德地图 Key（VITE_AMAP_KEY）'
    mapReady.value = false
    message.value = demoMode
        ? `已连接：${deviceRows.value.filter(item => item.online).length}/${deviceRows.value.length} 台设备在线 · 地图服务未配置，显示业务对象降级面板`
      : '地图服务未配置，请设置 VITE_AMAP_KEY'
    return
  }
  mapFallbackMode.value = false
  mapReady.value = false
  const currentEpoch = ++mapLoadEpoch
  try {
    const amap = await withMapDeadline(loadAmap())
    if (currentEpoch !== mapLoadEpoch || !document.getElementById('map')) return
    AMap = amap
    // Use the official raster standard layer for 2D label compatibility.
    map = new AMap.Map('map', {
      zoom: 15.9,
      center: demoMode ? [121.033716, 28.373656] : [120.6753, 28.0086],
      viewMode: '2D',
      layers: [standardBasemap(AMap)],
      terrain: false,
      // 采用克制的 2.5D 视角：保留方向感，同时保证道路、地名和任务点清楚。
      pitch: 0,
      rotation: 0,
      rotateEnable: true,
      pitchEnable: false,
      buildingAnimation: true,
      zooms: [3, 20],
      // 使用高德默认矢量底图，保证 3D 模式下道路与地名标识可见。
      // 恢复道路、地名和 POI 标识；较低俯视角可减少楼块对文字的遮挡。
      features: ['bg', 'road', 'point'],
      showLabel: true,
      showBuildingBlock: false,
      // Muted blue-gray buildings: lighter roofs and shaded facades.
      roofColor: '#B8CFDF',
      wallColor: '#7899B2',
    })
    stopMapLoading = monitorMapLoading(map, {
      onReady() { if (currentEpoch === mapLoadEpoch) mapReady.value = true },
      onError(reason) {
        if (currentEpoch !== mapLoadEpoch) return
        mapLoadError.value = reason; mapFallbackMode.value = true; mapReady.value = false
      },
    })
    await renderMarkers()
  } catch (error) {
    if (currentEpoch !== mapLoadEpoch) return
    mapFallbackMode.value = true; mapReady.value = false
    mapLoadError.value = '地图初始化失败。请检查网络、WebGL 与地图 Key 安全配置。'
  } finally {
    if (currentEpoch === mapLoadEpoch) loadingMap = false
  }
}
async function renderMarkers() {
  if (!map || !AMap) return
  const active = new Set()
  const positionedRows = mapLayers.value.devices
    ? deviceRows.value.filter(validPosition)
    : []
  await Promise.all(positionedRows.map(async row => {
    active.add(row.deviceId)
    const className = row.sos ? 'marker marker--sos' : row.vision ? 'marker marker--vision' : row.online ? 'marker marker--online' : 'marker marker--offline'
    const content = `<div class="${className}"><span>${deviceDisplayId(row.deviceId).replace('helmet_', '#')}</span></div>`
    const position = await convertGpsPosition(row)
    let marker = markers.get(row.deviceId)
    if (!marker) {
      marker = new AMap.Marker({ position, content, offset: new AMap.Pixel(-20, -20), title: deviceDisplayId(row.deviceId) })
      marker.setMap(map); markers.set(row.deviceId, marker)
      if (markers.size === 1 && Math.abs(position[0]) > 0.1 && Math.abs(position[1]) > 0.1) map.setCenter(position)
    } else { marker.setPosition(position); marker.setContent(content) }
  }))
  markers.forEach((marker, id) => { if (!active.has(id)) { marker.setMap(null); markers.delete(id); convertedPositions.delete(id) } })

  // 绘制各设备的「导航目的地」标记（GCJ-02，与 AMap 一致），让态势总览也能看到任务终点。
  const destActive = new Set()
  if (mapLayers.value.destinations) Object.entries(navTargets.value).forEach(([deviceId, t]) => {
    if (t.status !== 'ACTIVE' || !isFinite(parseFloat(t.longitude)) || !isFinite(parseFloat(t.latitude))) return
    destActive.add(deviceId)
    const pos = [parseFloat(t.longitude), parseFloat(t.latitude)]
    const title = `目的地 · ${t.name || ''}${t.address ? '（' + t.address + '）' : ''}`
    const content = `<div class="dest-marker"><span class="dest-pin">📍</span><span class="dest-label">${t.name || '目的地'}</span></div>`
    let marker = destMarkers.get(deviceId)
    if (!marker) {
      marker = new AMap.Marker({ position: pos, title, content, offset: new AMap.Pixel(-12, -28), anchor: 'bottom-center' })
      marker.setMap(map); destMarkers.set(deviceId, marker)
    } else { marker.setPosition(pos); marker.setContent(content); marker.setTitle(title) }
  })
  destMarkers.forEach((marker, id) => { if (!destActive.has(id)) { marker.setMap(null); destMarkers.delete(id) } })

  await renderOverlays()
  await renderEventMarkers()
  await applySelectedMapEventFocus()
}
async function renderOverlays() {
  if (!map || !AMap) return
  const active = new Set()
  const visibleFences = mapLayers.value.geofences ? geofences.value : []
  await Promise.all(visibleFences.map(async fence => {
    active.add(fence.id)
    const highlighted = selectedMapFenceIds.value.includes(fence.id)
    const stroke = highlighted ? '#2d72ea' : fence.type === 'DANGER' ? '#ff6673' : fence.type === 'MISSION' ? '#38d4ff' : '#52d6a4'
    if (fence.shapeType === 'POLYGON') {
      let pts = []
      try { pts = JSON.parse(fence.pointsJson || '[]') } catch (error) { pts = [] }
      if (pts.length >= 3) {
        const path = await Promise.all(pts.map(([lng, lat]) => convertRawPosition(lng, lat)))
        let polygon = fencePolygons.get(fence.id)
        const options = { path, strokeWeight: highlighted ? 4 : 2, strokeColor: stroke, fillColor: stroke, fillOpacity: highlighted ? 0.2 : 0.12, zIndex: highlighted ? 160 : 80 }
        if (!polygon) { polygon = new AMap.Polygon(options); polygon.setMap(map); fencePolygons.set(fence.id, polygon) } else polygon.setOptions(options)
      }
    } else {
      const center = await convertRawPosition(fence.longitude, fence.latitude)
      let circle = fenceCircles.get(fence.id)
      const options = { center, radius: fence.radiusMeters, strokeWeight: highlighted ? 4 : 2, strokeColor: stroke, fillColor: stroke, fillOpacity: highlighted ? 0.2 : 0.12, zIndex: highlighted ? 160 : 80 }
      if (!circle) { circle = new AMap.Circle(options); circle.setMap(map); fenceCircles.set(fence.id, circle) } else circle.setOptions(options)
    }
  }))
  fenceCircles.forEach((circle, id) => { if (!active.has(id)) { circle.setMap(null); fenceCircles.delete(id) } })
  fencePolygons.forEach((polygon, id) => { if (!active.has(id)) { polygon.setMap(null); fencePolygons.delete(id) } })
  if (trackLine) { trackLine.setMap(null); trackLine = null }
  if (trackStartMarker) { trackStartMarker.setMap(null); trackStartMarker = null }
  if (trackEndMarker) { trackEndMarker.setMap(null); trackEndMarker = null }
  if (trackPlaybackMarker) { trackPlaybackMarker.setMap(null); trackPlaybackMarker = null }
  if (mapLayers.value.tracks && trackPoints.value.length) {
    const path = await Promise.all(trackPoints.value.map(point => convertRawPosition(point.longitude, point.latitude)))
    if (path.some(p => Math.abs(p[0]) > 0.1 && Math.abs(p[1]) > 0.1)) {
      if (path.length > 1) {
        trackLine = new AMap.Polyline({ path, strokeColor: '#ffd166', strokeWeight: 5, strokeOpacity: .9, lineJoin: 'round' })
        trackLine.setMap(map)
      }
      trackStartMarker = new AMap.Marker({ position: path[0], title: `轨迹起点 · ${formatTime(trackPoints.value[0].reportedAt)}`, label: { content: '起点', direction: 'top' } })
      trackEndMarker = new AMap.Marker({ position: path[path.length - 1], title: `轨迹终点 · ${formatTime(trackPoints.value[trackPoints.value.length - 1].reportedAt)}`, label: { content: '终点', direction: 'top' } })
      trackStartMarker.setMap(map)
      trackEndMarker.setMap(map)
      await updateTrackPlaybackMarker()
    }
  }
}

async function updateTrackPlaybackMarker() {
  if (!map || !AMap || !mapLayers.value.tracks || !playbackTrackPoint.value) return
  const point = playbackTrackPoint.value
  const position = await convertRawPosition(point.longitude, point.latitude)
  const content = '<div class="track-playback-pin" role="img" aria-label="轨迹回放位置">▶</div>'
  if (!trackPlaybackMarker) {
    trackPlaybackMarker = new AMap.Marker({ position, content, offset: new AMap.Pixel(-14, -14), title: `回放位置 · ${formatTime(point.reportedAt)}`, zIndex: 210 })
    trackPlaybackMarker.setMap(map)
    return
  }
  trackPlaybackMarker.setPosition(position)
  trackPlaybackMarker.setContent(content)
  trackPlaybackMarker.setTitle(`回放位置 · ${formatTime(point.reportedAt)}`)
}

function stopTrackPlayback() {
  trackPlaybackRunning.value = false
  if (trackPlaybackTimer) clearInterval(trackPlaybackTimer)
  trackPlaybackTimer = null
}

function setTrackPlaybackIndex(index) {
  const last = Math.max(trackPoints.value.length - 1, 0)
  trackPlaybackIndex.value = Math.max(0, Math.min(last, Number(index) || 0))
  updateTrackPlaybackMarker()
}

function startTrackPlaybackTimer() {
  if (trackPlaybackTimer) clearInterval(trackPlaybackTimer)
  if (!trackPlaybackRunning.value || trackPoints.value.length < 2) return
  const interval = Math.max(160, Math.round(900 / trackPlaybackSpeed.value))
  trackPlaybackTimer = setInterval(() => {
    if (trackPlaybackIndex.value >= trackPoints.value.length - 1) {
      stopTrackPlayback()
      return
    }
    setTrackPlaybackIndex(trackPlaybackIndex.value + 1)
  }, interval)
}

function setTrackPlaybackSpeed(speed) {
  const allowed = [0.5, 1, 2, 4]
  trackPlaybackSpeed.value = allowed.includes(Number(speed)) ? Number(speed) : 1
  if (trackPlaybackRunning.value) startTrackPlaybackTimer()
}

function toggleTrackPlayback() {
  if (trackPoints.value.length < 2) return
  if (trackPlaybackRunning.value) {
    stopTrackPlayback()
    return
  }
  if (trackPlaybackIndex.value >= trackPoints.value.length - 1) trackPlaybackIndex.value = 0
  trackPlaybackRunning.value = true
  updateTrackPlaybackMarker()
  startTrackPlaybackTimer()
}

function resetTrackPlayback() {
  stopTrackPlayback()
  trackPlaybackIndex.value = 0
}

async function renderEventMarkers() {
  if (!map || !AMap) return
  const active = new Set()
  const cutoff = Date.now() - 48 * 60 * 60 * 1000
  const visibleEvents = mapLayers.value.events
    ? events.value.filter(event => {
      const timestamp = new Date(event.occurredAt).getTime()
      const hasCoordinate = Number.isFinite(Number(event.latitude)) && Number.isFinite(Number(event.longitude)) && (event.latitude !== 0 || event.longitude !== 0)
      return hasCoordinate && (event.id === selectedMapEventId.value || !isEventTerminal(event.status) || timestamp >= cutoff)
    })
    : []
  await Promise.all(visibleEvents.map(async event => {
    active.add(event.id)
    const position = await convertRawPosition(Number(event.longitude), Number(event.latitude))
    const tone = event.type === 'SOS' || event.severity === 'CRITICAL' ? 'sos' : event.type === 'VISION' ? 'vision' : 'normal'
    const selected = event.id === selectedMapEventId.value ? ' event-pin--selected' : ''
    const content = `<div class="event-pin event-pin--${tone}${selected}" role="img" aria-label="${eventTypeLabel(event.type)}"><span>${tone === 'sos' ? '!' : tone === 'vision' ? '◉' : '•'}</span></div>`
    let marker = eventMarkers.get(event.id)
    if (!marker) {
      marker = new AMap.Marker({ position, content, offset: new AMap.Pixel(-15, -15), title: `${eventTypeLabel(event.type)} · ${event.summary || deviceDisplayId(event.deviceId)}` })
      marker.on('click', () => { selectMapEvent(event); view.value = 'events' })
      marker.setMap(map); eventMarkers.set(event.id, marker)
    } else { marker.setPosition(position); marker.setContent(content); marker.setzIndex(selected ? 220 : 120) }
  }))
  eventMarkers.forEach((marker, id) => { if (!active.has(id)) { marker.setMap(null); eventMarkers.delete(id) } })
}

async function applySelectedMapEventFocus() {
  if (!pendingMapFocus || !map || !AMap || selectedMapEventId.value == null) return
  const event = events.value.find(item => item.id === selectedMapEventId.value)
  if (!event || !Number.isFinite(Number(event.latitude)) || !Number.isFinite(Number(event.longitude)) || (event.latitude === 0 && event.longitude === 0)) {
    pendingMapFocus = false
    return
  }
  const position = await convertRawPosition(Number(event.longitude), Number(event.latitude))
  map.setZoomAndCenter(17, position)
  const marker = eventMarkers.get(event.id)
  if (marker) marker.setzIndex(220)
  pendingMapFocus = false
}

async function focusEventOnMap(event) {
  if (!event) return
  selectMapEvent(event)
  pendingMapFocus = true
  mapLayers.value = { ...mapLayers.value, devices: true, tracks: true, events: true, geofences: true }
  if (event.deviceId) selectedTrackDevice.value = event.deviceId
  view.value = 'screen'
  await loadTrack()
  if (map && AMap) {
    await renderMarkers()
    await applySelectedMapEventFocus()
  }
}

function selectMapEvent(event) {
  selectedMapEventId.value = event?.id ?? null
  selectedMapFenceIds.value = event ? findEventFenceIds(event) : []
}

function findEventFenceIds(event) {
  const ids = new Set()
  if (missionContext.value?.areaFenceId != null) ids.add(missionContext.value.areaFenceId)
  if (!Number.isFinite(Number(event.latitude)) || !Number.isFinite(Number(event.longitude))) return [...ids]
  for (const fence of geofences.value.filter(item => item.active)) {
    if (eventIsInsideFence(event, fence)) ids.add(fence.id)
  }
  return [...ids]
}

function eventIsInsideFence(event, fence) {
  const latitude = Number(event.latitude)
  const longitude = Number(event.longitude)
  if (fence.shapeType === 'POLYGON') {
    let points = []
    try { points = JSON.parse(fence.pointsJson || '[]') } catch (_) { return false }
    return points.length >= 3 && pointInPolygon(longitude, latitude, points)
  }
  const fenceLatitude = Number(fence.latitude)
  const fenceLongitude = Number(fence.longitude)
  const radiusMeters = Number(fence.radiusMeters)
  return Number.isFinite(fenceLatitude) && Number.isFinite(fenceLongitude) && Number.isFinite(radiusMeters) && radiusMeters > 0 && pointDistanceM({ latitude, longitude }, { latitude: fenceLatitude, longitude: fenceLongitude }) <= radiusMeters
}

function pointInPolygon(longitude, latitude, points) {
  let inside = false
  for (let i = 0, j = points.length - 1; i < points.length; j = i, i += 1) {
    const [xi, yi] = points[i].map(Number)
    const [xj, yj] = points[j].map(Number)
    if (!Number.isFinite(xi) || !Number.isFinite(yi) || !Number.isFinite(xj) || !Number.isFinite(yj)) return false
    const crosses = ((yi > latitude) !== (yj > latitude)) && (longitude < (xj - xi) * (latitude - yi) / (yj - yi) + xi)
    if (crosses) inside = !inside
  }
  return inside
}

// ---------- 设备控制 ----------
async function sendCommand(deviceId, command) {
  if (demoMode) {
    // 演示模式：只本地回显，绝不发送到真实设备。
    commandState.value[deviceId] = 'DELIVERED（演示）'
    commandMessage.value = `已模拟下发指令「${command}」；演示模式未发送到真实设备。`
    return
  }
  commandState.value[deviceId] = '正在下发…'
  try {
    const created = await request('/commands', { method: 'POST', headers: { 'content-type': 'application/json' }, body: JSON.stringify({ deviceId, command }) })
    for (let attempt = 0; attempt < 12; attempt += 1) {
      await new Promise(resolve => setTimeout(resolve, 1000))
      const result = await request(`/commands/${created.requestId}`)
      commandState.value[deviceId] = result.status
      if (result.status !== 'PENDING') return
    }
  } catch (error) { commandState.value[deviceId] = '下发失败' }
}

// ---------- 任务 ----------
async function saveMission() {
  if (!missionDraft.value.scenario.trim()) { missionMessage.value = '请填写任务名称/情景'; return }
  if (demoMode) {
    missionContext.value = {
      missionType: missionDraft.value.missionType,
      scenario: missionDraft.value.scenario,
      constraints: missionDraft.value.constraints,
      detectTargets: [...missionDraft.value.detectTargets],
      areaFenceId: missionAreaFenceId.value,
      updatedAt: new Date().toISOString(),
    }
    missionDirty.value = false
    missionMessage.value = '任务已保存（演示，仅本地）；未写入真实后台。'
    return
  }
  missionSaving.value = true; missionMessage.value = ''
  try {
    const payload = { missionType: missionDraft.value.missionType, scenario: missionDraft.value.scenario, constraints: missionDraft.value.constraints, detectTargets: missionDraft.value.detectTargets, areaFenceId: missionAreaFenceId.value }
    const saved = await request('/mission-context', { method: 'PUT', headers: { 'content-type': 'application/json' }, body: JSON.stringify(payload) })
    missionDirty.value = false; syncMission(saved); missionMessage.value = '任务已保存，将作为指挥简报供语音问答参考'
  } catch (error) { missionMessage.value = `保存失败：${error.message}` }
  finally { missionSaving.value = false }
}
async function clearMission() {
  if (demoMode) {
    if (!missionContext.value.updatedAt) { missionMessage.value = '当前无任务可清空'; return }
    missionContext.value = { missionType: null, scenario: null, constraints: null, detectTargets: null, areaFenceId: null, updatedAt: null }
    missionDirty.value = false
    missionMessage.value = '任务已清空（演示，仅本地）'
    return
  }
  missionSaving.value = true; missionMessage.value = ''
  try {
    if (!missionContext.value.updatedAt) { missionMessage.value = '当前无任务可清空'; return }
    await request('/mission-context', { method: 'DELETE' })
    missionDirty.value = false; syncMission({ missionType: null, scenario: null, constraints: null, detectTargets: null, areaFenceId: null, updatedAt: null }); missionMessage.value = '任务已清空'
  } catch (error) { missionMessage.value = `清空失败：${error.message}` }
  finally { missionSaving.value = false }
}

// ---------- 事件 ----------
async function createEvent() {
  commandMessage.value = ''
  const selected = deviceRows.value.find(item => item.deviceId === eventDraft.value.deviceId)
  const payload = { ...eventDraft.value, type: 'MANUAL_REPORT', latitude: Number(eventDraft.value.latitude || selected?.latitude), longitude: Number(eventDraft.value.longitude || selected?.longitude) }
  if (demoMode) {
    const event = {
      id: 'demo-event-local-' + Date.now(),
      type: payload.type,
      severity: payload.severity,
      status: 'OPEN',
      deviceId: payload.deviceId,
      summary: payload.summary || '现场人工登记事件',
      occurredAt: new Date().toISOString(),
      latitude: Number.isFinite(payload.latitude) ? payload.latitude : null,
      longitude: Number.isFinite(payload.longitude) ? payload.longitude : null,
    }
    events.value = [event, ...events.value]
    eventDraft.value.summary = ''
    commandMessage.value = '事件已登记（演示，仅本地）'
    return
  }
  try { await request('/events', { method: 'POST', headers: { 'content-type': 'application/json' }, body: JSON.stringify(payload) }); eventDraft.value.summary = ''; commandMessage.value = '事件已登记'; await refresh() }
  catch (error) { commandMessage.value = `事件登记失败：${error.message}` }
}
async function changeEventStatus(id, status) {
  if (demoMode) {
    events.value = events.value.map(item => String(item.id) === String(id) ? { ...item, status } : item)
    commandMessage.value = `事件状态已更新为 ${status}（演示，仅本地）`
    if (selectedTimelineEventId.value === id) await loadEventTimeline(id)
    return
  }
  try {
    await request(`/events/${id}/status`, { method: 'PATCH', headers: { 'content-type': 'application/json' }, body: JSON.stringify({ status }) })
    await refresh()
    if (selectedTimelineEventId.value === id) await loadEventTimeline(id)
  } catch (error) { commandMessage.value = `事件更新失败：${error.message}` }
}
async function deleteEvent(id) {
  if (!confirm('删除此事件？不可恢复')) return
  if (demoMode) {
    events.value = events.value.filter(item => String(item.id) !== String(id))
    commandMessage.value = '事件已删除（演示，仅本地）'
    return
  }
  try { await request(`/events/${id}`, { method: 'DELETE' }); commandMessage.value = '事件已删除'; await refresh() } catch (error) { commandMessage.value = `删除失败：${error.message}` }
}
async function loadEventTimeline(id) {
  eventTimelineLoading.value = true; eventTimelineMessage.value = ''
  try {
    if (demoMode) {
      const event = events.value.find(item => item.id === id)
      const demo = getDemoData()
      eventTimeline.value = demo.eventTimelines?.[id] || (event ? [{ id: 'demo-' + id, eventId: id, action: 'CREATED', actor: 'DEMO', fromStatus: null, toStatus: event.status, note: '演示数据事件', occurredAt: event.occurredAt }] : [])
    } else eventTimeline.value = await request(`/events/${id}/timeline`)
    if (!eventTimeline.value.length) eventTimelineMessage.value = '该事件暂无时间线记录'
  } catch (error) {
    eventTimeline.value = []; eventTimelineMessage.value = `时间线加载失败：${error.message}`
  } finally { eventTimelineLoading.value = false }
}
async function toggleEventTimeline(event) {
  if (selectedTimelineEventId.value === event.id) {
    selectedTimelineEventId.value = null; eventTimeline.value = []; eventTimelineMessage.value = ''; return
  }
  selectedTimelineEventId.value = event.id
  await loadEventTimeline(event.id)
}
async function loadEventEvidence(id) {
  eventEvidenceLoading.value = true; eventEvidenceMessage.value = ''
  try {
    if (demoMode) {
      eventEvidence.value = getDemoData().eventEvidence?.[id] || []
    } else eventEvidence.value = await request(`/events/${id}/evidence`)
    if (!eventEvidence.value.length) eventEvidenceMessage.value = '该识别事件尚未关联可复核证据'
  } catch (error) {
    eventEvidence.value = []; eventEvidenceMessage.value = `证据读取失败：${error.message}`
  } finally { eventEvidenceLoading.value = false }
}
async function toggleEventEvidence(event) {
  if (selectedEvidenceEventId.value === event.id) {
    selectedEvidenceEventId.value = null; eventEvidence.value = []; eventEvidenceMessage.value = ''; return
  }
  selectedEvidenceEventId.value = event.id
  await loadEventEvidence(event.id)
}
async function reviewEventEvidence(eventId, evidenceId, status, reviewedClass = null) {
  eventEvidenceUpdatingId.value = evidenceId; eventEvidenceMessage.value = ''
  try {
    if (demoMode) {
      eventEvidence.value = eventEvidence.value.map(item => item.id === evidenceId
        ? { ...item, reviewStatus: status, reviewedClass: reviewedClass || item.detectedClass, reviewedBy: '演示指挥员', reviewedAt: new Date().toISOString() }
        : item)
    } else {
      await request(`/events/${eventId}/evidence/${evidenceId}/review`, {
        method: 'PATCH', headers: { 'content-type': 'application/json' },
        body: JSON.stringify({ status, reviewedClass }),
      })
      await loadEventEvidence(eventId)
      if (selectedTimelineEventId.value === eventId) await loadEventTimeline(eventId)
    }
    eventEvidenceMessage.value = '复核结论已记录到事件时间线'
  } catch (error) { eventEvidenceMessage.value = `复核提交失败：${error.message}` }
  finally { eventEvidenceUpdatingId.value = null }
}
async function exportEventEvidence(event) {
  try {
    if (demoMode) {
      eventEvidenceMessage.value = '演示模式仅展示复核清单，不下载模拟训练数据'
      return
    }
    const response = await fetch(`${apiBase}/events/${event.id}/evidence/export`, {
      headers: getSessionToken() ? { Authorization: `Bearer ${getSessionToken()}` } : {},
    })
    if (!response.ok) throw new Error(`请求失败 (${response.status})`)
    const url = URL.createObjectURL(await response.blob())
    const anchor = document.createElement('a')
    anchor.href = url; anchor.download = `event-${event.id}-reviewed-evidence.csv`; anchor.click()
    URL.revokeObjectURL(url)
    eventEvidenceMessage.value = '已导出人工复核清单；该文件不会触发模型训练'
  } catch (error) { eventEvidenceMessage.value = `导出失败：${error.message}` }
}

// ---------- 派单 ----------
async function createDispatch() {
  if (demoMode) {
    const dispatch = {
      id: 'demo-dispatch-local-' + Date.now(),
      title: dispatchDraft.value.title || '未命名调度任务',
      details: dispatchDraft.value.details,
      priority: dispatchDraft.value.priority,
      assignedDeviceId: dispatchDraft.value.assignedDeviceId,
      eventId: dispatchDraft.value.eventId,
      status: 'PENDING',
      deliveryStatus: 'QUEUED',
      createdAt: new Date().toISOString(),
    }
    dispatches.value = [dispatch, ...dispatches.value]
    dispatchDraft.value = { title: '', details: '', priority: 'HIGH', assignedDeviceId: dispatchDraft.value.assignedDeviceId, eventId: null }
    commandMessage.value = '调度任务已创建（演示，仅本地），模拟等待设备回执'
    return
  }
  try {
    await request('/dispatches', { method: 'POST', headers: { 'content-type': 'application/json' }, body: JSON.stringify(dispatchDraft.value) })
    dispatchDraft.value = { title: '', details: '', priority: 'HIGH', assignedDeviceId: dispatchDraft.value.assignedDeviceId, eventId: null }
    commandMessage.value = '调度任务已创建，正在等待设备回执'
    await refresh()
  } catch (error) { commandMessage.value = `调度创建失败：${error.message}` }
}
async function changeDispatchStatus(id, status) {
  if (demoMode) {
    dispatches.value = dispatches.value.map(item => String(item.id) === String(id) ? { ...item, status, deliveryStatus: status === 'DONE' ? 'ACKED' : item.deliveryStatus } : item)
    commandMessage.value = `调度状态已更新为 ${status}（演示，仅本地）`
    return
  }
  try { await request(`/dispatches/${id}/status`, { method: 'PATCH', headers: { 'content-type': 'application/json' }, body: JSON.stringify({ status }) }); await refresh() } catch (error) { commandMessage.value = `调度更新失败：${error.message}` }
}
async function retryDispatch(id) {
  if (demoMode) {
    dispatches.value = dispatches.value.map(item => String(item.id) === String(id) ? { ...item, deliveryStatus: 'QUEUED' } : item)
    commandMessage.value = '已模拟重新下发任务（演示，仅本地）'
    return
  }
  try { await request(`/dispatches/${id}/retry`, { method: 'POST' }); commandMessage.value = '已重新尝试下发任务'; await refresh() } catch (error) { commandMessage.value = `重试失败：${error.message}` }
}
function dispatchForEvent(event) {
  dispatchDraft.value = { ...dispatchDraft.value, title: `${event.type === 'SOS' ? '处置SOS' : '处置事件'}#${event.deviceId}`, details: event.summary || '', eventId: event.id }
  view.value = 'comm'; commandMessage.value = '已带入已确认事件，请选择执行救援的设备后下发调度任务'
}

// ---------- 围栏 ----------
function setFenceMode(mode) { fenceDraft.value.shapeType = mode; if (mode === 'CIRCLE') fenceDraft.value.points = [] }
function clearPlaceSearch() {
  ++placeSearchEpoch; placeSearchController?.abort(); placeSearchController = null
  placeSearching.value = false; searchResults.value = []; placeSearchMessage.value = ''; placeSearchFailed.value = false
}
function clearDistrictSearch() {
  ++districtSearchEpoch; districtSearchController?.abort(); districtSearchController = null
  districtSearching.value = false; districtSearchMessage.value = ''; districtSearchFailed.value = false
}
async function searchPlace() {
  clearPlaceSearch()
  if (demoMode) { placeSearchFailed.value = true; placeSearchMessage.value = '演示模式不请求真实地址接口，请在正式模式验证地点搜索'; return }
  const name = districtQuery.value.trim(), run = placeSearchEpoch
  placeSearchController = new AbortController()
  placeSearching.value = true; placeSearchMessage.value = '正在查询地点…'
  try {
    const pois = await lookupMapPlaces(name, request, { signal: placeSearchController.signal })
    if (run !== placeSearchEpoch) return
    searchResults.value = pois
    if (pois.length && (!map || !AMap || !mapReady.value || mapFallbackMode.value)) { placeSearchMessage.value = `已找到 ${pois.length} 个候选地址；二维底图恢复后即可点击定位。地址查询与底图加载独立。`; return }
    if (pois.length === 1) { selectPlace(pois[0]); return }
    placeSearchMessage.value = pois.length ? `找到 ${pois.length} 个候选，请核对下方地址并点击定位。不会自动选取重名地点。` : '未找到有坐标的地点，请补充城市、区县或完整地址后重试'
  } catch (error) {
    if (run !== placeSearchEpoch || error.name === 'AbortError') return
    placeSearchFailed.value = true; placeSearchMessage.value = error.message
  } finally { if (run === placeSearchEpoch) { placeSearching.value = false; placeSearchController = null } }
}
function selectPlace(poi) {
  const loc = mapLocation(poi?.location)
  if (!map || !AMap || !loc || !mapReady.value || mapFallbackMode.value) { placeSearchFailed.value = true; placeSearchMessage.value = '地图未就绪或该地点没有有效坐标，无法定位'; return }
  if (mouseTool) { mouseTool.close(true); mouseTool = null }
  if (searchMarker) searchMarker.setMap(null)
  if (districtPreview) { districtPreview.setMap(null); districtPreview = null }
  searchMarker = new AMap.Marker({ position: loc, title: poi.name })
  searchMarker.setMap(map)
  map.setZoomAndCenter(15, loc)
  pendingMapFocus = false
  drawingFence.value = false
  placeSearchFailed.value = false
  placeSearchMessage.value = `已定位到「${poi.name}」${poi.address ? ' · ' + poi.address : ''}。仅移动地图，不保存围栏或下发任务。`
}
async function importDistrict() {
  clearDistrictSearch()
  if (!map || !AMap || !mapReady.value || mapFallbackMode.value) { districtSearchFailed.value = true; districtSearchMessage.value = '二维底图尚未加载完成，暂不能预览边界'; return }
  const run = districtSearchEpoch, targetMap = map
  districtSearchController = new AbortController()
  districtSearching.value = true; districtSearchMessage.value = '正在查询区县边界…'
  try {
    const district = await lookupMapDistrict(districtImport.value, AMap, { signal: districtSearchController.signal })
    if (run !== districtSearchEpoch || map !== targetMap) return
    const outline = district.outline
    const wgs = outline.map(([lng, lat]) => { const w = sharedGcjToWgs(lng, lat); return [Number(w.lng.toFixed(6)), Number(w.lat.toFixed(6))] })
    if (mouseTool) { mouseTool.close(true); mouseTool = null }
    if (searchMarker) { searchMarker.setMap(null); searchMarker = null }
    if (districtPreview) districtPreview.setMap(null)
    districtPreview = new AMap.Polygon({ path: outline, strokeColor: '#38d4ff', fillColor: '#38d4ff', fillOpacity: 0.15, strokeWeight: 2 })
    districtPreview.setMap(map)
    map.setFitView([districtPreview], false, [80, 255, 80, 255])
    fenceDraft.value.shapeType = 'POLYGON'; fenceDraft.value.points = wgs
    drawingFence.value = false; pendingMapFocus = false
    districtSearchMessage.value = `已预览「${district.name}」边界（${wgs.length} 顶点）。尚未保存，请填写围栏名称再保存。`
  } catch (error) {
    if (run !== districtSearchEpoch || error.name === 'AbortError') return
    districtSearchFailed.value = true; districtSearchMessage.value = error.message
  } finally { if (run === districtSearchEpoch) { districtSearching.value = false; districtSearchController = null } }
}
async function createFence() {
  if (fenceDraft.value.shapeType === 'POLYGON') {
    if (fenceDraft.value.points.length < 3) { commandMessage.value = '多边形至少需要 3 个顶点'; return }
  } else if (!fenceDraft.value.latitude || !fenceDraft.value.longitude || !fenceDraft.value.radiusMeters) {
    commandMessage.value = '请填写圆心坐标与半径'; return
  }
  const isPoly = fenceDraft.value.shapeType === 'POLYGON'
  const payload = {
    name: fenceDraft.value.name, type: fenceDraft.value.type, shapeType: fenceDraft.value.shapeType, active: true,
    latitude: isPoly ? null : Number(fenceDraft.value.latitude),
    longitude: isPoly ? null : Number(fenceDraft.value.longitude),
    radiusMeters: isPoly ? null : Number(fenceDraft.value.radiusMeters),
    points: isPoly ? fenceDraft.value.points : null,
  }
  if (demoMode) {
    geofences.value = [...geofences.value, { id: 'demo-fence-local-' + Date.now(), ...payload, pointsJson: isPoly ? JSON.stringify(payload.points) : null }]
    fenceDraft.value.name = ''
    if (tempCircle) { tempCircle.setMap(null); tempCircle = null }
    if (searchMarker) { searchMarker.setMap(null); searchMarker = null }
    if (districtPreview) { districtPreview.setMap(null); districtPreview = null }
    commandMessage.value = isPoly ? '多边形围栏已保存（演示，仅本地）' : '电子围栏已保存（演示，仅本地）'
    return
  }
  try { await request('/geofences', { method: 'POST', headers: { 'content-type': 'application/json' }, body: JSON.stringify(payload) }); fenceDraft.value.name = ''; if (tempCircle) { tempCircle.setMap(null); tempCircle = null } if (searchMarker) { searchMarker.setMap(null); searchMarker = null } if (districtPreview) { districtPreview.setMap(null); districtPreview = null } commandMessage.value = isPoly ? '多边形围栏已保存' : '电子围栏已保存'; await refresh() } catch (error) { commandMessage.value = `围栏保存失败：${error.message}` } }
async function deleteFence(id) {
  if (demoMode) {
    geofences.value = geofences.value.filter(fence => String(fence.id) !== String(id))
    commandMessage.value = '围栏已删除（演示，仅本地）'
    return
  }
  try { await request(`/geofences/${id}`, { method: 'DELETE' }); await refresh() } catch (error) { commandMessage.value = `围栏删除失败：${error.message}` }
}
function startDrawFence() {
  if (!map || !AMap) { commandMessage.value = '地图未就绪（在态势总览中圈划）'; return }
  if (drawingFence.value) {
    drawingFence.value = false
    if (mouseTool) { mouseTool.close(true); mouseTool = null }
    if (tempCircle) { tempCircle.setMap(null); tempCircle = null }
    return
  }
  if (searchMarker) { searchMarker.setMap(null); searchMarker = null }
  if (districtPreview) { districtPreview.setMap(null); districtPreview = null }
  drawingFence.value = true
  AMap.plugin('AMap.MouseTool', () => {
    mouseTool = new AMap.MouseTool(map)
    if (fenceDraft.value.shapeType === 'POLYGON') {
      mouseTool.polygon({ strokeColor: '#ff6673', fillColor: '#ff6673', fillOpacity: 0.15, strokeWeight: 2 })
      mouseTool.on('draw', (event) => {
        const polygon = event.obj
        const wgs = polygon.getPath().map(p => { const w = sharedGcjToWgs(p.getLng(), p.getLat()); return [Number(w.lng.toFixed(6)), Number(w.lat.toFixed(6))] })
        fenceDraft.value.points = wgs
        if (tempCircle) tempCircle.setMap(null)
        tempCircle = polygon
        drawingFence.value = false
        mouseTool.close(); mouseTool = null
        commandMessage.value = `已圈定 ${wgs.length} 个顶点的多边形 — 填名称后保存`
      })
    } else {
      mouseTool.circle({ strokeColor: '#ff6673', fillColor: '#ff6673', fillOpacity: 0.15, strokeWeight: 2 })
      mouseTool.on('draw', (event) => {
        const circle = event.obj
        const center = circle.getCenter()
        const wgs = sharedGcjToWgs(center.getLng(), center.getLat())
        fenceDraft.value.latitude = Number(wgs.lat.toFixed(6))
        fenceDraft.value.longitude = Number(wgs.lng.toFixed(6))
        fenceDraft.value.radiusMeters = Math.max(10, Math.round(circle.getRadius()))
        if (tempCircle) tempCircle.setMap(null)
        tempCircle = circle
        drawingFence.value = false
        mouseTool.close(); mouseTool = null
        commandMessage.value = `已圈定：中心 (${fenceDraft.value.latitude}, ${fenceDraft.value.longitude})，半径 ${fenceDraft.value.radiusMeters}m — 填名称后保存`
      })
    }
  })
}

// ---------- 通讯 ----------
async function sendGuidance() {
  if (demoMode) {
    const eventId = guidanceDraft.value.eventId || selectedMapEventId.value || null
    guidances.value = [{ id: 'demo-guidance-local-' + Date.now(), deviceId: guidanceDraft.value.deviceId, content: guidanceDraft.value.content, eventId, deliveryStatus: 'PUBLISHED', createdAt: new Date().toISOString() }, ...guidances.value]
    guidanceDraft.value.content = ''
    guidanceDraft.value.eventId = null
    commandMessage.value = '指导已下发（演示，仅本地），模拟等待终端播报回执'
    return
  }
  try {
    const eventId = guidanceDraft.value.eventId || selectedMapEventId.value || null
    const result = await request('/guidance', { method: 'POST', headers: { 'content-type': 'application/json' }, body: JSON.stringify({ ...guidanceDraft.value, eventId }) })
    guidanceDraft.value.content = ''
    guidanceDraft.value.eventId = null
    commandMessage.value = result.deliveryStatus === 'PUBLISHED' ? '指导已下发，等待终端播报回执' : '指导已进入队列，等待 MQTT 连接'
    await refresh()
  } catch (error) { commandMessage.value = `指导发送失败：${error.message}` }
}

// ---------- 影像 ----------
async function capturePhoto() {
  const camera = selectedCamera.value
  if (!camera) { cameraState.value = '未发现已配置摄像头，暂不能下达拍照任务'; return }
  if (demoMode) {
    // 演示模式：本地追加一张演示快照，模拟"手动拍照"闭环。
    const template = getDemoData().snapshots[0]
    cameraBusy.value = true; cameraState.value = `正在向 ${camera.cameraId} 下达拍照任务…`
    snapshots.value = [{ id: 'demo-snapshot-local-' + Date.now(), cameraId: camera.cameraId, capturedAt: new Date().toISOString(), imageUrl: template?.imageUrl || '', detectionLabel: '手动拍照（演示）' }, ...snapshots.value]
    cameraState.value = '拍照任务：DONE（演示，仅本地）'
    commandMessage.value = '已模拟下发拍照任务，并生成一张演示快照'
    cameraBusy.value = false
    return
  }
  cameraBusy.value = true; cameraState.value = `正在向 ${camera.cameraId} 下达拍照任务…`
  try {
    const task = await request(`/cameras/${camera.cameraId}/capture`, { method: 'POST', headers: { 'content-type': 'application/json' }, body: JSON.stringify({ reason: 'manual_command_center' }) })
    for (let attempt = 0; attempt < 18; attempt += 1) {
      await new Promise(resolve => setTimeout(resolve, 1000))
      const result = await request(`/cameras/capture-tasks/${task.requestId}`)
      cameraState.value = `拍照任务：${result.status}`
      if (result.status !== 'PENDING') { await refresh(); return }
    }
  } catch (error) { cameraState.value = `拍照下发失败：${error.message}` }
  finally { cameraBusy.value = false }
}
function imageUrl(snapshot) { return `${apiBase.replace(/\/api$/, '')}${snapshot.imageUrl}` }
async function deleteSnapshot(id, cameraId = selectedCamera.value?.cameraId) {
  if (!cameraId) { commandMessage.value = '未选择摄像头，无法删除快照'; return }
  if (!confirm('删除这张快照？')) return
  if (demoMode) { snapshots.value = snapshots.value.filter(item => String(item.id) !== String(id)); commandMessage.value = '快照已删除（演示，仅本地）'; return }
  try { await request(`/cameras/${cameraId}/snapshots/${id}`, { method: 'DELETE' }); commandMessage.value = '快照已删除'; await refresh() } catch (error) { commandMessage.value = `删除失败：${error.message}` }
}
async function clearSnapshots() {
  const cameraId = selectedCamera.value?.cameraId
  if (!cameraId) { commandMessage.value = '未选择摄像头，无法清空快照'; return }
  if (!confirm('清空所有快照？（不可恢复）')) return
  if (demoMode) { const removed = snapshots.value.length; snapshots.value = []; commandMessage.value = `已清理 ${removed} 张快照（演示，仅本地）`; return }
  try { const result = await request(`/cameras/${cameraId}/snapshots`, { method: 'DELETE' }); commandMessage.value = `已清理 ${result.deleted} 张快照`; await refresh() } catch (error) { commandMessage.value = `清理失败：${error.message}` }
}

// ---------- 轨迹 ----------
async function loadTrack() {
  if (demoMode) {
    resetTrackPlayback()
    await renderOverlays()
    commandMessage.value = `演示数据：已取得 ${trackPoints.value.length} 个近 ${trackHours.value} 小时轨迹点`
    return
  }
  if (!selectedTrackDevice.value) {
    setTrackPoints([])
    resetTrackPlayback()
    await renderOverlays()
    return
  }
  try {
    setTrackPoints(await request(`/devices/${selectedTrackDevice.value}/track?hours=${trackHours.value}`))
    resetTrackPlayback()
    await renderOverlays()
    if (trackLine) map.setFitView([trackLine], false, [40, 40, 40, 40])
    commandMessage.value = `已取得 ${trackPoints.value.length} 个近 ${trackHours.value} 小时轨迹点`
  } catch (error) { commandMessage.value = `轨迹读取失败：${error.message}` }
}

// ---------- 工具 ----------
function summarizeTrack(points) {
  if (!points.length) return { count: 0, distanceM: 0, startAt: null, endAt: null, durationMin: 0, gapCount: 0 }
  let distanceM = 0
  let gapCount = 0
  for (let i = 1; i < points.length; i += 1) {
    distanceM += pointDistanceM(points[i - 1], points[i])
    if ((new Date(points[i].reportedAt) - new Date(points[i - 1].reportedAt)) > 5 * 60 * 1000) gapCount += 1
  }
  const startAt = points[0].reportedAt
  const endAt = points[points.length - 1].reportedAt
  return { count: points.length, distanceM, startAt, endAt, durationMin: Math.max(0, Math.round((new Date(endAt) - new Date(startAt)) / 60000)), gapCount }
}

// 轨迹清洗阈值：决定地图上的「起点」是否可信、里程是否被 GPS 抖动注水。
const TRACK_ORIGIN_MIN_DIST_M = 50      // 首步的绝对下限，小于此值不再判为离群
const TRACK_ORIGIN_STEP_RATIO = 8       // 首步 > 后续典型步长 × 该倍数 → 冷启动离群首点
const TRACK_JUMP_MIN_DIST_M = 100       // 异常跳点的绝对下限
const TRACK_JUMP_STEP_RATIO = 10        // 单步 > 典型步长 × 该倍数 且超速 → 异常跳点
const TRACK_JUMP_MIN_SPEED_MPS = 15     // 异常跳点的速度下限
const TRACK_STATIONARY_MERGE_M = 10     // 位移小于此值的相邻点视为停驻抖动，并入上一点

function medianNumber(values) {
  const list = values.filter(value => Number.isFinite(value)).sort((a, b) => a - b)
  if (!list.length) return 0
  const mid = Math.floor(list.length / 2)
  return list.length % 2 ? list[mid] : (list[mid - 1] + list[mid]) / 2
}

function medianStepM(points) {
  const steps = []
  for (let i = 1; i < points.length; i += 1) steps.push(pointDistanceM(points[i - 1], points[i]))
  return medianNumber(steps)
}

function setTrackPoints(rawPoints) {
  const sorted = Array.isArray(rawPoints) ? [...rawPoints].sort((a, b) => new Date(a.reportedAt) - new Date(b.reportedAt)) : []
  const usable = []
  const rejected = []
  for (const rawPoint of sorted) {
    const latitude = Number(rawPoint.latitude)
    const longitude = Number(rawPoint.longitude)
    const reportedAtMs = new Date(rawPoint.reportedAt).getTime()
    if (!Number.isFinite(latitude) || !Number.isFinite(longitude) || latitude === 0 || longitude === 0) {
      rejected.push({ ...rawPoint, reason: '无效坐标' })
      continue
    }
    if (!Number.isFinite(reportedAtMs)) {
      rejected.push({ ...rawPoint, reason: '无效时间' })
      continue
    }
    if (!demoMode && reportedAtMs < Date.now() - (trackHours.value * 60 * 60 * 1000 + 5 * 60 * 1000)) {
      rejected.push({ ...rawPoint, reason: '超出查询时间窗' })
      continue
    }
    usable.push({ ...rawPoint, latitude, longitude })
  }

  // 冷启动离群首点：GPS 刚锁星时的第一个 fix 精度很差（实测偏出 150 米以上），
  // 它会直接变成地图上那个假的「起点」。判据 = 首步远大于后续的典型步长：
  // 设备停驻时典型步长只有几米，首步却有上百米，一次就能认出来。
  if (usable.length >= 4) {
    const restTypicalStepM = medianStepM(usable.slice(1))
    const firstStepM = pointDistanceM(usable[0], usable[1])
    if (firstStepM > Math.max(TRACK_ORIGIN_MIN_DIST_M, TRACK_ORIGIN_STEP_RATIO * restTypicalStepM)) {
      rejected.push({ ...usable[0], reason: `冷启动离群首点（偏离下一点 ${Math.round(firstStepM)}m）` })
      usable.shift()
    }
  }

  let rawGapCount = 0
  for (let i = 1; i < usable.length; i += 1) {
    if ((new Date(usable[i].reportedAt).getTime() - new Date(usable[i - 1].reportedAt).getTime()) > 5 * 60 * 1000) rawGapCount += 1
  }
  trackGapCount.value = rawGapCount

  const typicalStepM = medianStepM(usable)
  // 阈值同时受典型步长约束：设备真的在移动时（步长本来就大）不会误杀正常相邻点。
  const jumpLimitM = Math.max(TRACK_JUMP_MIN_DIST_M, TRACK_JUMP_STEP_RATIO * typicalStepM)
  const accepted = []
  for (const point of usable) {
    const previous = accepted[accepted.length - 1]
    if (previous) {
      const intervalSec = (new Date(point.reportedAt).getTime() - new Date(previous.reportedAt).getTime()) / 1000
      if (intervalSec <= 0) {
        rejected.push({ ...point, reason: '重复或倒序时间点' })
        continue
      }
      const distanceM = pointDistanceM(previous, point)
      const speedMps = distanceM / intervalSec
      // 山地徒步/车辆救援都不应出现短时间跨越上百米且超速的定位跳变。
      if (distanceM > jumpLimitM && speedMps > TRACK_JUMP_MIN_SPEED_MPS) {
        rejected.push({ ...point, reason: `异常跳点（${Math.round(speedMps)}m/s）` })
        continue
      }
      // 设备停驻时 GPS 抖动会一步步累加出几百米虚假里程：位移小于阈值的点并入上一点，
      // 坐标跟随最新位置、时间保留该段起点的时间，保证地图上的「起点」既准确又不会后移。
      if (distanceM < TRACK_STATIONARY_MERGE_M) {
        rejected.push({ ...point, reason: '静止抖动合并' })
        accepted[accepted.length - 1] = { ...point, reportedAt: previous.reportedAt }
        continue
      }
    }
    accepted.push(point)
  }
  trackPoints.value = accepted
  trackRejectedPoints.value = rejected
}
function pointDistanceM(a, b) {
  const radians = Math.PI / 180
  const dLat = (b.latitude - a.latitude) * radians
  const dLon = (b.longitude - a.longitude) * radians
  const x = Math.sin(dLat / 2) ** 2 + Math.cos(a.latitude * radians) * Math.cos(b.latitude * radians) * Math.sin(dLon / 2) ** 2
  return 6371000 * 2 * Math.atan2(Math.sqrt(x), Math.sqrt(1 - x))
}
function formatTrackDistance(distanceM) { return distanceM >= 1000 ? `${(distanceM / 1000).toFixed(2)} km` : `${Math.round(distanceM)} m` }
function formatTime(value) { return value ? new Date(value).toLocaleString() : '未上报' }
function formatTimeShort(value) { return value ? new Date(value).toLocaleTimeString() : '--' }
function formatAge(seconds) {
  if (!Number.isFinite(seconds)) return '未知时间'
  if (seconds < 60) return `${seconds} 秒前`
  if (seconds < 3600) return `${Math.floor(seconds / 60)} 分钟前`
  return `${Math.floor(seconds / 3600)} 小时前`
}
function deliveryLabel(status) {
  return ({ PENDING: '等待下发', SENT: '已发送', ACKED: '设备已确认', TIMEOUT: '回执超时', FAILED: '下发失败', QUEUED: '设备离线待重试', PUBLISHED: '已下发', PLAYED: '已播放' })[status] || status || '未知'
}
function severityLabel(sev) { return ({ CRITICAL: '危急', HIGH: '高', NORMAL: '一般', LOW: '低' })[sev] || sev || '一般' }
function eventTypeLabel(type) { return ({ SOS: 'SOS求救', VISION: '摄像头识别', MANUAL_REPORT: '人工上报', GEOFENCE: '围栏告警' })[type] || type || '事件' }
function typeBadgeClass(type) { return ({ SOS: 'badge-sos', VISION: 'badge-vision', MANUAL_REPORT: 'badge-manual', GEOFENCE: 'badge-fence' })[type] || '' }
function statusLabel(status) { return ({ OPEN: '待确认', ACKNOWLEDGED: '已确认', DISPATCHED: '已派遣', IN_PROGRESS: '处置中', RESOLVED: '已办结', FALSE_ALARM: '误报', CANCELLED: '已取消' })[status] || status }
function missionTypeList() { return ['搜救', '消防', '医疗', '巡查', '地震救援', '水域救援', '山地救援', '失联人员搜寻'] }

// 初始化/销毁：只由 App.vue 调用一次（避免每个组件各自启动定时器）
async function init() {
  if (timer) clearInterval(timer)
  if (demoMode) { applyDemoData(); return }
  await refresh(); await loadModuleCatalog(); await loadMap(); await loadTrack(); timer = setInterval(refresh, 3000)
}
function unloadMap() {
  mapLoadEpoch += 1
  clearPlaceSearch(); clearDistrictSearch()
  stopMapLoading?.(); stopMapLoading = null; loadingMap = false
  stopTrackPlayback()
  if (map) map.destroy()
  map = null; mouseTool = null; tempCircle = null; searchMarker = null; districtPreview = null
  trackLine = null; trackStartMarker = null; trackEndMarker = null; trackPlaybackMarker = null
  markers.clear(); destMarkers.clear(); convertedPositions.clear(); fenceCircles.clear(); fencePolygons.clear(); eventMarkers.clear()
  mapReady.value = false
}
function dispose() {
  clearInterval(timer)
  stopTrackPlayback()
  timer = null
  unloadMap()
  AMap = null
  mapOnlineAllowed.value = false
}

export function useRescue() {
  return {
    apiBase, view, navItems, init, dispose, demoMode, mapDestinationDraft,
    activeMapArea, viewingAreaFenceId, mapRegionMessage, mapRegionSaving, saveMapRegion, showTaskRegion,
    devices, presence, operationalDevices, events, geofences, dispatches, guidances, snapshots, cameras,
    selectedTimelineEventId, eventTimeline, eventTimelineLoading, eventTimelineMessage,
    selectedEvidenceEventId, eventEvidence, eventEvidenceLoading, eventEvidenceMessage, eventEvidenceUpdatingId,
    rescueTasks, selfChecks,
    missionContext, missionDraft, missionDirty, missionSaving, missionMessage, missionAreaFenceId,
    eventDraft, dispatchDraft, guidanceDraft, fenceDraft, districtQuery, districtImport, searchResults,
    placeSearching, placeSearchMessage, placeSearchFailed, districtSearching, districtSearchMessage, districtSearchFailed, clearPlaceSearch, clearDistrictSearch,
    selectedTrackDevice, selectedCameraId, selectedCamera, trackHours, trackPoints, trackSummary, trackQuality, trackRejectedPoints, trackPlaybackIndex, trackPlaybackSpeed, trackPlaybackRunning, playbackTrackPoint, commandState, commandMessage, cameraBusy, cameraState, drawingFence, selectedMapEventId, selectedMapEvent, selectedMapDispatches, selectedMapFenceIds,
    message, mapReady, mapFallbackMode, mapLoadError, mapOnlineAllowed, lastRefreshedAt, mapLayers,
    activeMissionDeviceId, missionTrackActive, syncMissionTrackLayer,
    selectedMonitorDevice, sensorHistory, sensorHistoryFull, sensorHistoryHours, sensorHistoryMessage, sensorHistoryFallback,
    moduleCatalog, selfCheckByDevice,
    deviceRows, deviceRowsWithType, filteredDeviceRows, deviceTypeFilter, deviceTypeFromId, deviceTypeLabel, deviceTypeShort, deviceDisplayId, wgsToGcj: sharedWgsToGcj,
    openEvents, sosEvents, criticalEvents, detectionEvents, activeGeofences, dispatchColumns, chatMessages, isEventTerminal,
    targetLabelMap, missionTargetOptions, missionTargetsLabel, recentAlerts,
    request, refresh, loadMap, unloadMap, renderMarkers, renderOverlays, focusEventOnMap,
    sendNavigation, navigationFor, navigationAction, navTargets, refreshNavTargets, finishRescueTask, deleteRescueTask,
    loadModuleCatalog, catalogFor, addModule, removeModule, loadSensorHistory,
    sendCommand, saveMission, clearMission, createEvent, changeEventStatus, deleteEvent, loadEventTimeline, toggleEventTimeline, loadEventEvidence, toggleEventEvidence, reviewEventEvidence, exportEventEvidence,
    createDispatch, changeDispatchStatus, retryDispatch, dispatchForEvent,
    setFenceMode, searchPlace, selectPlace, importDistrict, createFence, deleteFence, startDrawFence,
    sendGuidance, capturePhoto, imageUrl, deleteSnapshot, clearSnapshots, loadCameraSnapshots, loadTrack, toggleTrackPlayback, setTrackPlaybackIndex, setTrackPlaybackSpeed,
    formatTime, formatTimeShort, formatAge, formatTrackDistance, deliveryLabel, severityLabel, eventTypeLabel, typeBadgeClass, statusLabel, missionTypeList,
  }
}
