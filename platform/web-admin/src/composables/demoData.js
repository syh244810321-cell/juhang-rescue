import demoPersonImage from '../assets/demo-detection/person-0000.jpg'
import demoCatImage from '../assets/demo-detection/cat-0000.jpg'
import demoDogImage from '../assets/demo-detection/dog-0000.jpg'
import { DEMO_REGION, regionFence } from '../utils/taskRegion.js'

// Fictional team/incident positions for the GIS demo, placed in the Yandang Mountain region.
// Never reuse these coordinates as real device telemetry or incident records.
const minutesAgo = (minutes) => new Date(Date.now() - minutes * 60 * 1000).toISOString()
const hoursAgo = (hours) => minutesAgo(hours * 60)
const daysAgo = (days) => minutesAgo(days * 24 * 60)

// 演示用体征/环境采样序列：近 24 小时、每 15 分钟一条，覆盖四台设备。
// 目的：让「趋势」折线图与「每小时平均」柱状图都有足够形态可看，而不是孤立几个点。
// 注：原生字段名 recordedAt，由 useRescue.loadSensorHistory 归一化为与后端一致的
// reportedAt 后再进图表（后端 TelemetrySensorPoint 用的就是 reportedAt）。
const sensorHistoryDemo = (() => {
  const baselines = [
    { deviceId: 'vest_01', heartRate: 76, spo2: 97, temperature: 31.8, humidity: 55 },
    { deviceId: 'helmet_01', heartRate: 82, spo2: 98, temperature: 32.4, humidity: 52 },
    { deviceId: 'vest_02', heartRate: 69, spo2: 99, temperature: 30.9, humidity: 58 },
    { deviceId: 'helmet_02', heartRate: 91, spo2: 96, temperature: 33.1, humidity: 49 },
  ]
  const STEP_MIN = 5
  const STEPS = 24 * 60 / STEP_MIN // 288 步 → 覆盖近 24 小时
  const rows = []
  for (const base of baselines) {
    for (let i = STEPS; i >= 0; i--) {
      const phase = i / STEPS
      const wave = Math.sin(phase * Math.PI * 4)
      const drift = (1 - phase) * 1.2 // 随时间缓慢升温，呼应 vest_01 的「环境温度偏高」
      const climb = i <= 24 ? (24 - i) * 0.55 : 0 // 最近两小时一次短时爬升，模拟运动负荷
      rows.push({
        deviceId: base.deviceId,
        recordedAt: minutesAgo(i * STEP_MIN),
        heartRate: Math.max(1, Math.round(base.heartRate + wave * 6 + climb)),
        spo2: Math.max(1, Math.round(base.spo2 + Math.sin(phase * Math.PI * 3))),
        temperature: Number((base.temperature + drift + wave * 0.6).toFixed(1)),
        humidity: Math.round(base.humidity - wave * 3),
      })
    }
  }
  return rows
})()

export function getDemoData() {
  const data = {
    devices: [
      { deviceId: 'helmet_01', name: '一号搜救头盔', timestamp: minutesAgo(0.5), deviceType: 'HELMET', heartRate: 82, spo2: 98, temperature: 32.4, heading: 126, latitude: 28.3989, longitude: 121.0971, battery: 78, alerts: [] },
      { deviceId: 'vest_01', name: '二号救援手环', timestamp: minutesAgo(2), deviceType: 'VEST', heartRate: 76, spo2: 97, temperature: 31.8, heading: 212, latitude: 28.3968, longitude: 121.0944, battery: 64, alerts: ['环境温度偏高'] },
      { deviceId: 'helmet_02', name: '三号搜救头盔', timestamp: minutesAgo(92), deviceType: 'HELMET', heartRate: 91, spo2: 96, temperature: 33.1, heading: 48, latitude: 28.4012, longitude: 121.0918, battery: 42, alerts: ['数据滞后'] },
      { deviceId: 'vest_02', name: '四号救援手环', timestamp: minutesAgo(13), deviceType: 'VEST', heartRate: 69, spo2: 99, temperature: 30.9, heading: 302, latitude: 28.3949, longitude: 121.1002, battery: 91, alerts: [] },
    ],
    presence: [
      { deviceId: 'helmet_01', status: 'ONLINE', lastSeenAt: minutesAgo(1), deviceType: 'HELMET' },
      { deviceId: 'vest_01', status: 'ONLINE', lastSeenAt: minutesAgo(2), deviceType: 'VEST' },
      { deviceId: 'helmet_02', status: 'ONLINE', lastSeenAt: minutesAgo(92), deviceType: 'HELMET' },
      { deviceId: 'vest_02', status: 'OFFLINE', lastSeenAt: minutesAgo(13), deviceType: 'VEST' },
    ],
    events: [
      { id: 'demo-event-001', type: 'SOS', severity: 'CRITICAL', status: 'OPEN', deviceId: 'helmet_01', summary: '疑似人员受困，持续发出求救信号', occurredAt: minutesAgo(8), latitude: 28.3989, longitude: 121.0971 },
      { id: 'demo-event-002', type: 'VISION', severity: 'HIGH', status: 'ACKNOWLEDGED', deviceId: 'vest_01', summary: '发现疑似受困人员目标，请求人工确认', occurredAt: minutesAgo(19), latitude: 28.3968, longitude: 121.0944 },
      { id: 'demo-event-003', type: 'MANUAL_REPORT', severity: 'NORMAL', status: 'IN_PROGRESS', deviceId: 'vest_02', summary: '北侧林道有落石，已安排绕行', occurredAt: minutesAgo(37), latitude: 28.3949, longitude: 121.1002 },
      { id: 'demo-event-004', type: 'GEOFENCE', severity: 'HIGH', status: 'RESOLVED', deviceId: 'helmet_02', summary: '队员短暂进入临时警戒区，已确认安全', occurredAt: hoursAgo(5), latitude: 28.4012, longitude: 121.0918 },
      { id: 'demo-event-005', type: 'VISION', severity: 'NORMAL', status: 'RESOLVED', deviceId: 'helmet_01', summary: '识别到山地车辆，已排除误报', occurredAt: daysAgo(1), latitude: 28.3981, longitude: 121.0962 },
      { id: 'demo-event-006', type: 'MANUAL_REPORT', severity: 'HIGH', status: 'RESOLVED', deviceId: 'vest_01', summary: '现场道路湿滑，已提醒队员降低速度', occurredAt: daysAgo(2), latitude: 28.3961, longitude: 121.0949 },
    ],
    geofences: [
      { id: 'demo-fence-01', name: '北侧临时警戒区', type: 'DANGER', shapeType: 'CIRCLE', latitude: 28.3984, longitude: 121.0965, radiusMeters: 180, active: true },
      { id: 'demo-fence-02', name: '南侧安全集结区', type: 'SAFE', shapeType: 'CIRCLE', latitude: 28.3948, longitude: 121.0992, radiusMeters: 120, active: true },
      { id: 'demo-fence-03', name: '林道搜寻范围', type: 'MISSION', shapeType: 'POLYGON', latitude: 28.3971, longitude: 121.0956, radiusMeters: 0, active: true, points: [] },
    ],
    dispatches: [
      { id: 'demo-dispatch-01', title: '前往北侧警戒区确认目标', details: '携带热成像设备，沿东侧林道接近，注意落石区域。', priority: 'HIGH', assignedDeviceId: 'helmet_01', eventId: 'demo-event-001', status: 'IN_PROGRESS', deliveryStatus: 'ACKED', createdAt: minutesAgo(12) },
      { id: 'demo-dispatch-02', title: '核验疑似受困人员画面', details: '请回传现场画面并确认是否需要增援。', priority: 'HIGH', assignedDeviceId: 'vest_01', eventId: 'demo-event-002', status: 'PENDING', deliveryStatus: 'SENT', createdAt: minutesAgo(20) },
      { id: 'demo-dispatch-03', title: '检查南侧安全集结区', details: '完成区域巡查并回报道路通行情况。', priority: 'NORMAL', assignedDeviceId: 'vest_02', eventId: null, status: 'DONE', deliveryStatus: 'ACKED', createdAt: hoursAgo(2) },
      { id: 'demo-dispatch-04', title: '携带急救包支援一号点', details: '从西侧通道进入，与 helmet_01 会合后回报伤员状态。', priority: 'CRITICAL', assignedDeviceId: 'helmet_02', eventId: 'demo-event-001', status: 'PENDING', deliveryStatus: 'TIMEOUT', createdAt: minutesAgo(7) },
      { id: 'demo-dispatch-05', title: '建立临时中继通信', details: '在道路转角部署中继节点，保持北侧搜救组链路稳定。', priority: 'HIGH', assignedDeviceId: 'vest_02', eventId: null, status: 'PENDING', deliveryStatus: 'QUEUED', createdAt: minutesAgo(16) },
      { id: 'demo-dispatch-06', title: '复核东侧绕行路线', details: '确认落石区域边界，标记可通行路段并同步指挥中心。', priority: 'NORMAL', assignedDeviceId: 'vest_01', eventId: 'demo-event-003', status: 'IN_PROGRESS', deliveryStatus: 'ACKED', createdAt: minutesAgo(28) },
      { id: 'demo-dispatch-07', title: '持续跟踪人员热源', details: '保持目标在画面中心，每三分钟上报一次定位变化。', priority: 'HIGH', assignedDeviceId: 'helmet_01', eventId: 'demo-event-002', status: 'IN_PROGRESS', deliveryStatus: 'ACKED', createdAt: minutesAgo(34) },
      { id: 'demo-dispatch-08', title: '完成西侧入口排查', details: '已排除次生风险，入口可供后续救援队伍通行。', priority: 'NORMAL', assignedDeviceId: 'helmet_02', eventId: null, status: 'DONE', deliveryStatus: 'ACKED', createdAt: hoursAgo(1) },
      { id: 'demo-dispatch-09', title: '补充集结区照明设备', details: '照明与警示灯已部署，现场值守人员确认正常。', priority: 'LOW', assignedDeviceId: 'vest_01', eventId: null, status: 'DONE', deliveryStatus: 'ACKED', createdAt: hoursAgo(3) },
    ],
    guidances: [
      { id: 'demo-guidance-01', deviceId: 'helmet_01', content: '保持低速接近警戒区，确认目标后先回传画面。', deliveryStatus: 'ACKED', createdAt: minutesAgo(10) },
      { id: 'demo-guidance-02', deviceId: 'vest_01', content: '请从南侧绕行，避开落石点并保持语音在线。', deliveryStatus: 'PLAYED', createdAt: minutesAgo(24) },
      { id: 'demo-guidance-03', deviceId: 'vest_02', content: '收到后回复“安全”，并继续观察周边道路。', deliveryStatus: 'SENT', createdAt: hoursAgo(1) },
      { id: 'demo-guidance-04', deviceId: 'helmet_02', content: '携带急救物资前往一号点，途中每五分钟回报位置。', deliveryStatus: 'SENT', createdAt: minutesAgo(15) },
      { id: 'demo-guidance-05', deviceId: 'vest_01', content: '完成东侧路线复核后，将可通行路段同步到任务地图。', deliveryStatus: 'ACKED', createdAt: minutesAgo(31) },
      { id: 'demo-guidance-06', deviceId: 'helmet_01', content: '已收到热源位置，请保持当前距离并等待增援会合。', deliveryStatus: 'PLAYED', createdAt: minutesAgo(6) },
    ],
    cameras: [
      { cameraId: 'camera_01', helmetId: 'helmet_01', name: '一号头盔摄像头', localIp: '192.168.1.81', online: true },
      { cameraId: 'camera_02', helmetId: 'helmet_02', name: '三号头盔摄像头', localIp: '192.168.1.82', online: false },
    ],
    snapshots: [
      { id: 'demo-snapshot-person', cameraId: 'camera_01', capturedAt: minutesAgo(11), imageUrl: demoPersonImage, detectionLabel: '识别目标 · 人 / person' },
      { id: 'demo-snapshot-cat', cameraId: 'camera_01', capturedAt: minutesAgo(18), imageUrl: demoCatImage, detectionLabel: '识别目标 · 猫 / cat' },
      { id: 'demo-snapshot-dog', cameraId: 'camera_01', capturedAt: minutesAgo(26), imageUrl: demoDogImage, detectionLabel: '识别目标 · 狗 / dog' },
    ],
    eventEvidence: {
      'demo-event-002': [{ id: 'demo-evidence-001', eventId: 'demo-event-002', snapshotRef: 'demo-snapshot-person', cameraSnapshotId: null, snapshotUrl: demoPersonImage, source: 'CAMERA_AI', detectedClass: 'person', confidence: 0.92, modelVersion: 'YOLOv11n · demo', boxesJson: '[{"label":"person","x":0.28,"y":0.12,"w":0.31,"h":0.72}]', reviewStatus: 'PENDING', capturedAt: minutesAgo(19), createdAt: minutesAgo(19) }],
      'demo-event-005': [{ id: 'demo-evidence-002', eventId: 'demo-event-005', snapshotRef: 'demo-snapshot-dog', cameraSnapshotId: null, snapshotUrl: demoDogImage, source: 'CAMERA_AI', detectedClass: 'dog', confidence: 0.78, modelVersion: 'YOLOv11n · demo', boxesJson: '[{"label":"dog","x":0.18,"y":0.22,"w":0.46,"h":0.49}]', reviewStatus: 'FALSE_POSITIVE', reviewedClass: 'vehicle', reviewNote: '人工排除为车辆', reviewedBy: '演示指挥员', reviewedAt: hoursAgo(22), capturedAt: daysAgo(1), createdAt: daysAgo(1) }],
    },
    eventTimelines: {
      'demo-event-001': [
        { id: 'demo-timeline-001', eventId: 'demo-event-001', action: 'CREATED', actor: 'SYSTEM', fromStatus: null, toStatus: 'OPEN', note: 'helmet_01 上报 SOS 求救信号', occurredAt: minutesAgo(8) },
      ],
      'demo-event-002': [
        { id: 'demo-timeline-002', eventId: 'demo-event-002', action: 'CREATED', actor: 'SYSTEM', fromStatus: null, toStatus: 'OPEN', note: 'vest_01 摄像头识别到疑似受困人员', occurredAt: minutesAgo(19) },
        { id: 'demo-timeline-003', eventId: 'demo-event-002', action: 'EVIDENCE_REVIEWED', actor: 'commander-north', fromStatus: 'OPEN', toStatus: 'OPEN', note: '证据已打开，等待现场人员确认目标', occurredAt: minutesAgo(17) },
        { id: 'demo-timeline-004', eventId: 'demo-event-002', action: 'STATUS_CHANGED', actor: 'commander-north', fromStatus: 'OPEN', toStatus: 'ACKNOWLEDGED', note: '已确认来源，准备安排现场核验', occurredAt: minutesAgo(15) },
      ],
      'demo-event-003': [
        { id: 'demo-timeline-005', eventId: 'demo-event-003', action: 'CREATED', actor: 'field-team-01', fromStatus: null, toStatus: 'OPEN', note: '现场人工登记北侧林道落石', occurredAt: minutesAgo(37) },
        { id: 'demo-timeline-006', eventId: 'demo-event-003', action: 'STATUS_CHANGED', actor: 'commander-north', fromStatus: 'OPEN', toStatus: 'ACKNOWLEDGED', note: '值守员确认落石情况', occurredAt: minutesAgo(34) },
        { id: 'demo-timeline-007', eventId: 'demo-event-003', action: 'DISPATCH_CREATED', actor: 'commander-north', fromStatus: 'ACKNOWLEDGED', toStatus: 'DISPATCHED', note: '派遣 vest_01 核验绕行路线', occurredAt: minutesAgo(30) },
        { id: 'demo-timeline-008', eventId: 'demo-event-003', action: 'GUIDANCE_SENT', actor: 'commander-north', fromStatus: 'DISPATCHED', toStatus: 'DISPATCHED', note: '从南侧绕行，避开落石点并保持语音在线', occurredAt: minutesAgo(28) },
        { id: 'demo-timeline-009', eventId: 'demo-event-003', action: 'STATUS_CHANGED', actor: 'field-team-01', fromStatus: 'DISPATCHED', toStatus: 'IN_PROGRESS', note: '现场开始复核可通行路段', occurredAt: minutesAgo(24) },
      ],
      'demo-event-005': [
        { id: 'demo-timeline-010', eventId: 'demo-event-005', action: 'CREATED', actor: 'SYSTEM', fromStatus: null, toStatus: 'OPEN', note: 'helmet_01 摄像头识别到目标', occurredAt: daysAgo(1) },
        { id: 'demo-timeline-011', eventId: 'demo-event-005', action: 'EVIDENCE_REVIEWED', actor: 'commander-north', fromStatus: 'OPEN', toStatus: 'OPEN', note: '人工复核：目标为车辆，不是人员或动物', occurredAt: hoursAgo(22) },
        { id: 'demo-timeline-012', eventId: 'demo-event-005', action: 'STATUS_CHANGED', actor: 'commander-north', fromStatus: 'OPEN', toStatus: 'FALSE_ALARM', note: '已排除误报', occurredAt: hoursAgo(21) },
      ],
    },
    rescueTasks: [
      { id: 'demo-task-01', locationName: '北侧林道 02 号点', deviceId: 'helmet_01', missionType: '搜救', scenario: '疑似失联人员搜寻', constraints: '避开落石区，保持视频回传', detectTargets: 'person,cat,dog', areaFenceId: 'demo-fence-03', startTime: minutesAgo(18), status: 'IN_PROGRESS' },
      { id: 'demo-task-02', locationName: '南侧溪谷入口', deviceId: 'vest_02', missionType: '巡查', scenario: '安全集结区巡检', constraints: '完成后返回集结区', detectTargets: 'person', startTime: daysAgo(1), endTime: hoursAgo(19), status: 'FINISHED' },
    ],
    selfChecks: [
      { deviceId: 'helmet_01', recordTime: minutesAgo(3), gps: 'OK', camera: 'OK', gyroscope: 'OK', lightSensor: 'OK', warningLight: 'OK' },
      { deviceId: 'vest_01', recordTime: minutesAgo(4), controller: 'OK', tempHumiditySensor: 'OK', heartRateSpo2Sensor: 'OK', batteryModule: 'OK', geomagneticSensor: 'OK', gps: 'OK', warningLight: 'OK' },
      { deviceId: 'helmet_02', recordTime: hoursAgo(2), gps: 'OK', camera: 'FAIL', gyroscope: 'OK', lightSensor: 'OK', warningLight: 'OK' },
      { deviceId: 'vest_02', recordTime: minutesAgo(5), controller: 'OK', tempHumiditySensor: 'OK', heartRateSpo2Sensor: 'OK', batteryModule: 'OK', geomagneticSensor: 'OK', gps: 'OK', warningLight: 'OK' },
    ],
    missionContext: { missionType: '搜救', scenario: '北侧林道失联人员搜寻', constraints: '优先确认 SOS 点位；避开落石区；保持视频回传', detectTargets: ['person', 'cat', 'dog'], areaFenceId: 'demo-fence-03', updatedAt: minutesAgo(16) },
    sensorHistory: sensorHistoryDemo,
    trackPoints: [
      { deviceId: 'helmet_01', reportedAt: minutesAgo(52), latitude: 28.3948, longitude: 121.0919 },
      { deviceId: 'helmet_01', reportedAt: minutesAgo(42), latitude: 28.3962, longitude: 121.0935 },
      { deviceId: 'helmet_01', reportedAt: minutesAgo(31), latitude: 28.3974, longitude: 121.0951 },
      { deviceId: 'helmet_01', reportedAt: minutesAgo(20), latitude: 28.3983, longitude: 121.0962 },
      { deviceId: 'helmet_01', reportedAt: minutesAgo(8), latitude: 28.3989, longitude: 121.0971 },
    ],
    // 各设备当前的导航目的地（供态势总览/救援大屏绘制「目的地」标记）。
    // 与 devices 同处一个坐标空间，随下面的整体平移一起落到演示区域。
    navTargets: {
      helmet_01: { name: '北侧林道 02 号点', address: '雁荡山林道北段（演示）', latitude: 28.3994, longitude: 121.0988, status: 'ACTIVE' },
      vest_01: { name: '南侧安全集结区', address: '雁荡山南麓（演示）', latitude: 28.3942, longitude: 121.1006, status: 'ACTIVE' },
    },
  }
  // Keep fictional objects together in the core mountain sample, not coastal plains.
  // This translation applies only to isolated demo telemetry, never real coordinates.
  for (const list of [data.devices, data.events, data.geofences, data.trackPoints, Object.values(data.navTargets)]) for (const row of list) {
    if (Number.isFinite(row.longitude)) row.longitude = Number((row.longitude - .0659).toFixed(6))
    if (Number.isFinite(row.latitude)) row.latitude = Number((row.latitude - .0218).toFixed(6))
  }
  const area = data.geofences.find(fence => fence.id === 'demo-fence-03')
  const payload = regionFence('雁荡山核心搜救区 · 演示', DEMO_REGION)
  Object.assign(area, payload, { pointsJson: JSON.stringify(payload.points) })
  return data
}

export const demoAccounts = [
  { username: '现场一组', online: true },
  { username: '林区巡查员', online: true },
  { username: '后方医疗组', online: false },
  { username: '值班管理员', online: false },
]

export const demoManagedAccounts = [
  { id: 'demo-account-01', username: 'demo-admin', displayName: '值班管理员', role: 'ADMIN', enabled: true, editable: false, managedByEnvironment: true, lastLoginAt: minutesAgo(2), createdAt: daysAgo(96) },
  { id: 'demo-account-02', username: 'commander-north', displayName: '北侧搜救指挥员', role: 'COMMANDER', enabled: true, editable: true, managedByEnvironment: false, lastLoginAt: minutesAgo(18), createdAt: daysAgo(64) },
  { id: 'demo-account-03', username: 'field-team-01', displayName: '现场一组', role: 'FIELD', enabled: true, editable: true, managedByEnvironment: false, lastLoginAt: minutesAgo(7), createdAt: daysAgo(42) },
  { id: 'demo-account-04', username: 'forest-patrol', displayName: '林区巡查员', role: 'FIELD', enabled: true, editable: true, managedByEnvironment: false, lastLoginAt: hoursAgo(3), createdAt: daysAgo(31) },
  { id: 'demo-account-05', username: 'medical-support', displayName: '后方医疗组', role: 'FIELD', enabled: true, editable: true, managedByEnvironment: false, lastLoginAt: hoursAgo(8), createdAt: daysAgo(28) },
  { id: 'demo-account-06', username: 'observer-backup', displayName: '备用观察账号', role: 'COMMANDER', enabled: false, editable: true, managedByEnvironment: false, lastLoginAt: null, createdAt: daysAgo(12) },
]

export const demoAuditLogs = [
  { id: 'demo-audit-01', actor: 'commander-north', action: 'DISPATCH_CREATED', targetType: 'DISPATCH', targetId: 'demo-dispatch-01', result: 'SUCCESS', detail: '创建调度任务并指派 helmet_01', createdAt: minutesAgo(4) },
  { id: 'demo-audit-02', actor: 'demo-admin', action: 'ACCOUNT_UPDATED', targetType: 'ACCOUNT', targetId: 'field-team-01', result: 'SUCCESS', detail: '更新账号角色与启用状态', createdAt: minutesAgo(11) },
  { id: 'demo-audit-03', actor: 'field-team-01', action: 'ACCESS_DENIED', targetType: 'HTTP', targetId: 'POST /api/dispatches', result: 'DENIED', detail: '现场队员不允许直接派遣任务', createdAt: minutesAgo(18) },
  { id: 'demo-audit-04', actor: 'commander-north', action: 'EVENT_STATUS_CHANGED', targetType: 'EVENT', targetId: 'demo-event-001', result: 'SUCCESS', detail: 'ACKNOWLEDGED → DISPATCHED', createdAt: minutesAgo(26) },
  { id: 'demo-audit-05', actor: 'demo-admin', action: 'ACCOUNT_PASSWORD_RESET', targetType: 'ACCOUNT', targetId: 'observer-backup', result: 'SUCCESS', detail: '管理员重置账号密码并撤销旧会话', createdAt: hoursAgo(2) },
]

export const demoMeetings = [
  { id: 'demo-meeting-01', topic: '北侧林道联合搜救', roomId: 'north-search-01', host: '演示指挥员', startedAt: minutesAgo(22), endedAt: null, participantCount: 3, participants: '演示指挥员、现场一组、林区巡查员', status: 1, remark: '当前演示会议' },
  { id: 'demo-meeting-02', topic: '南侧集结区交接', roomId: 'south-handoff-02', host: '演示指挥员', startedAt: hoursAgo(3), endedAt: hoursAgo(2), participantCount: 4, participants: '演示指挥员、后方医疗组、现场一组、值班管理员', status: 2, remark: '已完成现场交接' },
]
