<script setup>
import { computed, nextTick, onMounted, onBeforeUnmount, ref, watch } from 'vue'
import { useRescue } from '../composables/useRescue.js'
import { validPosition, destinationToWgs, pickedDestination, fencePoints } from '../utils/gisCoordinates.js'
import { mapResourceUrl, sameOriginMapUrl } from '../utils/gisPolicy.js'
import { DEMO_REGION, boundsFromCorners, bufferedRegion, containsPosition, fenceRegion, regionCentre, regionDimensions, validateRegion } from '../utils/taskRegion.js'
import { configureTerrainCamera, orbitAngles } from '../utils/terrainCamera.js'
import { declutterPlaces, parsePlaces, placesInBounds } from '../utils/mapPlaces.js'
import yandangPlaces from '../utils/yandangPlaces.js'
import 'cesium/Build/Cesium/Widgets/widgets.css'

const emit = defineEmits(['fallback'])
const { deviceRows, events, activeGeofences, trackPoints, navTargets, mapLayers, selectedMapEvent, focusEventOnMap, mapDestinationDraft, view, demoMode: rescueDemoMode, deviceDisplayId } = useRescue()
const { geofences, activeMapArea, viewingAreaFenceId, missionAreaFenceId, mapRegionMessage, mapRegionSaving, saveMapRegion } = useRescue()
// useRescue exposes a plain boolean, not a ref; strict comparison also fails closed
// if its type ever changes. Production cannot inherit a truthy ref as permission.
const demoMode = rescueDemoMode === true
const container = ref(null), ready = ref(false), status = ref('启动三维引擎'), error = ref('')
const terrainState = ref('等待高程'), imageryState = ref('等待底图'), contours = ref(false), picking = ref(false), picked = ref(null)
const longitude = ref(''), latitude = ref(''), targetName = ref('地图选取救援地点')
let C, viewer, handler, source, placeSource, openTerrain, stopped = false, removeTerrainError
const places = ref(demoMode ? parsePlaces(yandangPlaces) : []), showPlaces = ref(true), selectedPlace = ref(null)
const visiblePlaces = computed(() => placesInBounds(places.value, workingBounds.value))
const placeMessage = ref(''), cacheStats = ref(null), cameraHeading = ref(15), cameraPitch = ref(-40)
let orbitAnchor, labelTimer, removeTilesChanged, placesEpoch = 0, placesController
const configuredPlaces = String(import.meta.env.VITE_GIS_PLACES_URL || '').trim()
const terrainFailed = ref(false)
// All modes, including the fictional demo, require explicit per-session consent.
const onlineAllowed = ref(false), connecting = ref(false)
// 授权仍按"每次会话一次"：sessionStorage 关闭标签页即失效，不做跨会话的长期存储。
// 之前只放在内存里，导致在"数字态势 / 任务区划拨"之间来回切换（组件重建）就要重新授权，
// 一旦忘了授权，选中地区后地形仍是平的，看起来像加载失败。
const ONLINE_CONSENT_KEY = 'juhang-map-online-consent'
try { onlineAllowed.value = window.sessionStorage.getItem(ONLINE_CONSENT_KEY) === '1' } catch { onlineAllowed.value = false }
const onlineConfirmation = ref(false), regionConfirmation = ref(false)
const confirmationDialog = ref(null)
watch([onlineConfirmation, regionConfirmation], async ([online, region]) => {
  await nextTick()
  if (online || region) confirmationDialog.value?.showModal()
  else confirmationDialog.value?.close()
}, { flush: 'post' })
const terrainTint = ref(true)
const terrainExaggeration = ref(1)
const contourSpacing = ref(200), panel = ref(''), drawingRegion = ref(false), firstCorner = ref(null)
const regionName = ref('新的搜救区域'), regionDraft = ref({ west: '', south: '', east: '', north: '' }), bufferMetres = ref(1000)
const displayMode = ref('relief'), hasNormals = ref(false)
const configuredImagery = String(import.meta.env.VITE_CESIUM_IMAGERY_URL || '').trim()
const ionToken = String(import.meta.env.VITE_CESIUM_ION_TOKEN || '').trim()
const ionImagery = Number(import.meta.env.VITE_CESIUM_ION_IMAGERY_ASSET_ID || 0)
const hasImagery = Boolean(configuredImagery || (ionToken && ionImagery > 0))
const area = computed(() => fenceRegion(activeMapArea.value) || (demoMode ? DEMO_REGION : null))
const workingBounds = computed(() => area.value ? bufferedRegion(area.value, bufferMetres.value) : null)
const areaLabel = computed(() => activeMapArea.value?.name || (demoMode ? '雁荡山示范区域' : '尚未设置任务范围'))
const dimensions = computed(() => area.value ? regionDimensions(area.value) : null)
const outsideDevices = computed(() => workingBounds.value ? deviceRows.value.filter(p => validPosition(p) && !containsPosition(workingBounds.value, p)).length : 0)
const selectableAreas = computed(() => geofences.value.filter(fence => fenceRegion(fence)))
// 首屏引导：默认状态（未授权在线资源 / 未设任务范围）必须给出可见的下一步，
// 否则三维视图就是一个没有任何内容的光球，看起来像"没做完"。
// 注意：不能以 area 为前提 —— "尚未设置任务范围"恰恰是最常见的新用户状态。
const guideDismissed = ref('')
const guide = computed(() => {
  if (!ready.value || panel.value) return null
  if (!onlineAllowed.value) return {
    key: 'online',
    text: '三维地形尚未启用在线资源',
    hint: area.value ? '启用后可加载任务区山体高程。' : '启用后可加载高程；还需设置任务范围才会出现起伏。',
    actions: [{ label: '提示并启用在线地形', run: enableOnline }, ...(area.value ? [] : [{ label: '设置任务范围', run: () => openPanel('region') }])]
  }
  if (!area.value) return {
    key: 'region',
    text: '尚未设置任务范围 · 地形无起伏',
    hint: '当前只能看到椭球地面，并非加载失败。',
    actions: [{ label: '设置任务范围', run: () => openPanel('region') }, ...(hasImagery ? [{ label: displayMode.value === 'imagery' ? '返回立体地形' : '改用影像底图', run: () => { displayMode.value = displayMode.value === 'imagery' ? 'relief' : 'imagery' } }] : [])]
  }
  return null
})
let epoch = 0, imageryEpoch = 0, removeCameraChanged
let highestLevel = 0, tileErrors = 0, onlinePrompted = false
const reducedMotion = () => window.matchMedia('(prefers-reduced-motion: reduce)').matches
function requestRender() { if (viewer && !viewer.isDestroyed()) viewer.scene.requestRender() }
function centre() {
  if (area.value) return regionCentre(area.value)
  const positions = deviceRows.value.filter(validPosition)
  if (positions.length) return { longitude: positions.reduce((s, p) => s + Number(p.longitude), 0) / positions.length, latitude: positions.reduce((s, p) => s + Number(p.latitude), 0) / positions.length }
  return null
}
function fly(point, range = 4500, pitch = -40) {
  if (!viewer || !validPosition(point)) return
  const height = viewer.scene.globe.getHeight(C.Cartographic.fromDegrees(Number(point.longitude), Number(point.latitude))) || 0
  viewer.camera.flyToBoundingSphere(new C.BoundingSphere(C.Cartesian3.fromDegrees(Number(point.longitude), Number(point.latitude), height), 100), { offset: new C.HeadingPitchRange(C.Math.toRadians(15), C.Math.toRadians(pitch), range), duration: reducedMotion() ? 0 : 0.6 })
}
function reset() { const point = centre(), d = workingBounds.value && regionDimensions(workingBounds.value); if (point) fly(point, d ? Math.max(d.width, d.height) * 1.7 : 4500); else { viewer?.camera.flyHome(0); status.value = '请先设置任务范围' } }
function nadir() { const point = centre(), d = dimensions.value; if (point) fly(point, d ? Math.max(d.width, d.height) * 1.8 : 4500, -90) }
function zoom(direction) { if (!viewer) return; const distance = Math.max(100, viewer.camera.positionCartographic.height * .25); direction > 0 ? viewer.camera.zoomIn(distance) : viewer.camera.zoomOut(distance); requestRender() }
function syncCamera() {
  if (!viewer) return
  cameraHeading.value = Math.round(C.Math.toDegrees(viewer.camera.heading)) % 360
  cameraPitch.value = Math.round(C.Math.toDegrees(viewer.camera.pitch))
}
function captureOrbitAnchor() {
  if (!viewer) return
  const canvas = viewer.scene.canvas, ray = viewer.camera.getPickRay(new C.Cartesian2(canvas.clientWidth / 2, canvas.clientHeight / 2))
  orbitAnchor = ray && viewer.scene.globe.pick(ray, viewer.scene)
  if (!orbitAnchor && centre()) { const p = centre(); orbitAnchor = C.Cartesian3.fromDegrees(p.longitude, p.latitude, viewer.scene.globe.getHeight(C.Cartographic.fromDegrees(p.longitude, p.latitude)) || 0) }
}
function adjustCamera(heading = Number(cameraHeading.value), pitch = Number(cameraPitch.value)) {
  if (!viewer) return
  captureOrbitAnchor()
  if (!orbitAnchor) return
  const angles = orbitAngles(heading, pitch), range = Math.max(300, C.Cartesian3.distance(viewer.camera.positionWC, orbitAnchor))
  viewer.camera.cancelFlight()
  viewer.camera.lookAt(orbitAnchor, new C.HeadingPitchRange(C.Math.toRadians(angles.heading), C.Math.toRadians(angles.pitch), range))
  viewer.camera.lookAtTransform(C.Matrix4.IDENTITY)
  // Programmatic camera moves do not use the controller's gesture collision test.
  const position = viewer.camera.positionCartographic, ground = viewer.scene.globe.getHeight(position)
  if (Number.isFinite(ground) && position.height < ground * terrainExaggeration.value + 120) {
    viewer.camera.position = C.Cartesian3.fromRadians(position.longitude, position.latitude, ground * terrainExaggeration.value + 120)
  }
  syncCamera(); scheduleLabels(); requestRender()
}
function selectPlace(place, useDestination = false) {
  selectedPlace.value = place
  if (useDestination && setPoint(place)) { targetName.value = place.name; panel.value = 'destination' }
  else { panel.value = 'places'; fly(place, 2800) }
}
async function importPlaces(event) {
  const file = event.target.files?.[0]
  if (!file) return
  const run = ++placesEpoch
  placesController?.abort()
  try {
    if (file.size > 1048576) throw new Error('地名文件不能超过 1 MiB')
    const parsed = parsePlaces(JSON.parse(await file.text()))
    if (stopped || run !== placesEpoch) return
    places.value = parsed; selectedPlace.value = null; showPlaces.value = true
    placeMessage.value = `已导入 ${parsed.length} 个地名；仅在本地图会话使用，不上传。`
  } catch (e) { placeMessage.value = e.message || '无法读取地名文件'; error.value = placeMessage.value }
  finally { event.target.value = '' }
}
async function loadConfiguredPlaces() {
  if (!configuredPlaces) return
  const run = ++placesEpoch
  placesController = new AbortController()
  const timeout = setTimeout(() => placesController?.abort(), 10000)
  try {
    // Fixed same-origin file request: no mission bounds or telemetry in the URL.
    const url = sameOriginMapUrl(configuredPlaces, window.location.origin)
    const response = await fetch(url, { signal: placesController.signal, credentials: 'same-origin', redirect: 'error' })
    if (!response.ok) throw new Error(`地名库 HTTP ${response.status}`)
    const reader = response.body?.getReader()
    if (!reader) throw new Error('无法读取地名库')
    const chunks = []; let length = 0
    while (true) {
      const { done, value } = await reader.read()
      if (done) break
      length += value.byteLength
      if (length > 1048576) { await reader.cancel(); throw new Error('地名库不能超过 1 MiB，请制作区域包') }
      chunks.push(value)
    }
    const bytes = new Uint8Array(length); let offset = 0
    for (const chunk of chunks) { bytes.set(chunk, offset); offset += chunk.length }
    const parsed = parsePlaces(JSON.parse(new TextDecoder().decode(bytes)))
    if (stopped || run !== placesEpoch) return
    places.value = parsed; selectedPlace.value = null
    placeMessage.value = `已加载同源地名库 ${parsed.length} 个点；切换范围自动筛选。`
  } catch (e) { if (!stopped && run === placesEpoch) placeMessage.value = `地名库未接入：${e.message}；可导入本地 GeoJSON。` }
  finally { clearTimeout(timeout) }
}
function renderPlaces() {
  if (!placeSource || stopped) return
  placeSource.entities.removeAll()
  for (const place of visiblePlaces.value) {
    placeSource.entities.add({ id: place.id, position: C.Cartesian3.fromDegrees(place.longitude, place.latitude), properties: { placeId: place.id },
      point: { pixelSize: 5, color: C.Color.fromCssColorString('#eef3d5'), outlineColor: C.Color.fromCssColorString('#183629'), outlineWidth: 1, heightReference: C.HeightReference.CLAMP_TO_GROUND },
      label: { text: place.name, font: '600 14px sans-serif', fillColor: C.Color.fromCssColorString('#fffde5'), outlineColor: C.Color.fromCssColorString('#163122'), outlineWidth: 3, style: C.LabelStyle.FILL_AND_OUTLINE, showBackground: true, backgroundColor: C.Color.fromCssColorString('#102b25').withAlpha(.8), backgroundPadding: new C.Cartesian2(6, 4), pixelOffset: new C.Cartesian2(0, -22), heightReference: C.HeightReference.CLAMP_TO_GROUND, verticalOrigin: C.VerticalOrigin.BOTTOM },
    })
  }
  scheduleLabels(); requestRender()
}
function updatePlaceLabels() {
  if (!viewer || !placeSource || stopped) return
  const scene = viewer.scene, candidates = []
  for (const place of visiblePlaces.value) {
    const carto = C.Cartographic.fromDegrees(place.longitude, place.latitude), height = scene.globe.getHeight(carto) || 0
    const point = C.Cartesian3.fromDegrees(place.longitude, place.latitude, height * terrainExaggeration.value)
    const pixel = C.SceneTransforms.worldToWindowCoordinates(scene, point)
    if (pixel) candidates.push({ ...place, x: pixel.x, y: pixel.y, priority: place.id === selectedPlace.value?.id ? -1 : place.kind === 'peak' ? 0 : place.kind === 'settlement' ? 1 : 2 })
  }
  const accepted = new Set(declutterPlaces(candidates, scene.canvas.clientWidth, scene.canvas.clientHeight, viewer.camera.positionCartographic.height > 5000 ? 8 : 16))
  for (const entity of placeSource.entities.values) entity.show = showPlaces.value && accepted.has(entity.id)
  requestRender()
}
function scheduleLabels() { if (labelTimer || stopped) return; labelTimer = setTimeout(() => { labelTimer = null; updatePlaceLabels() }, 100) }
function terrainError() {
  if (stopped || terrainFailed.value) return
  terrainFailed.value = true; hasNormals.value = false; terrainState.value = '高程不可用 · 平面降级'
  error.value = '高程服务连接失败。当前平面不是山地地形；可切换二维或重试三维。'
  openTerrain?.dispose()
  if (viewer) { viewer.terrainProvider = new C.EllipsoidTerrainProvider(); viewer.scene.globe.material = undefined; requestRender() }
}
// 单个瓦片超时或失败不应该让整片地形退回平面（Cesium 会先用父级瓦片补洞，
// 后续视角变化还会重试）。只有连续多个瓦片都失败才判定高程服务不可用。
function tileFailed() { if (++tileErrors >= 4) terrainError() }
function toggleContours() {
  if (!viewer) return
  viewer.scene.globe.enableLighting = !terrainFailed.value && hasNormals.value
  for (let i = 0; i < viewer.imageryLayers.length; i++) viewer.imageryLayers.get(i).show = displayMode.value !== 'relief'
  if (terrainFailed.value || displayMode.value !== 'relief') viewer.scene.globe.material = undefined
  else if (terrainTint.value) {
    const canvas = document.createElement('canvas'); canvas.width = 128; canvas.height = 1
    const context = canvas.getContext('2d'), gradient = context.createLinearGradient(0, 0, 128, 0)
    for (const [stop, color] of [[0, '#779d83'], [.2, '#b0c29c'], [.5, '#d4ceb0'], [.8, '#e2ddce'], [1, '#f1eee5']]) gradient.addColorStop(stop, color)
    context.fillStyle = gradient; context.fillRect(0, 0, 128, 1)
    viewer.scene.globe.material = new C.Material({ fabric: {
      materials: { ramp: { type: 'ElevationRamp', uniforms: { image: canvas, minimumHeight: 0, maximumHeight: 1300 } }, contour: { type: 'ElevationContour', uniforms: { color: C.Color.fromCssColorString('#334e48').withAlpha(contours.value ? .26 : 0), spacing: contourSpacing.value, width: 1 } } },
      // Solid inspection surface is deliberate; imagery is a separate mode.
      components: { diffuse: 'mix(ramp.diffuse, contour.diffuse, contour.alpha)', alpha: '1.0' },
    } })
  } else viewer.scene.globe.material = contours.value ? C.Material.fromType('ElevationContour', { color: C.Color.fromCssColorString('#334e48').withAlpha(.26), spacing: contourSpacing.value, width: 1 }) : undefined
  requestRender()
}
function inView(point) { return validPosition(point) && (!workingBounds.value || containsPosition(workingBounds.value, point)) }
function addPoint(id, point, text, color, event) {
  if (!inView(point)) return
  source.entities.add({ id, position: C.Cartesian3.fromDegrees(Number(point.longitude), Number(point.latitude)), properties: event ? { eventId: String(event.id) } : undefined,
    point: { pixelSize: 12, color: C.Color.fromCssColorString(color), outlineColor: C.Color.WHITE, outlineWidth: 2, heightReference: C.HeightReference.CLAMP_TO_GROUND },
    label: { text, show: !event || event.id === selectedMapEvent.value?.id, font: '12px sans-serif', fillColor: C.Color.fromCssColorString('#eaf4fa'), showBackground: true, backgroundColor: C.Color.fromCssColorString('#122a38').withAlpha(.9), backgroundPadding: new C.Cartesian2(6, 4), pixelOffset: new C.Cartesian2(0, event ? -48 : -24), heightReference: C.HeightReference.CLAMP_TO_GROUND, distanceDisplayCondition: new C.DistanceDisplayCondition(0, event ? 25000 : 2600) },
  })
}
function renderObjects() {
  if (!source || stopped) return
  source.entities.suspendEvents()
  try {
    source.entities.removeAll()
    if (mapLayers.value.devices) for (const d of deviceRows.value) addPoint('device-' + d.deviceId, d, `${d.displayId} · ${!d.online ? '离线' : d.stale ? '滞后' : '在线'}`, !d.online ? '#7c8899' : d.stale ? '#d89519' : '#149e7c')
    if (mapLayers.value.events) for (const e of events.value) addPoint('event-' + e.id, e, `${e.type === 'SOS' ? 'SOS' : '事件'} · ${deviceDisplayId(e.deviceId)}`, e.type === 'SOS' ? '#df425c' : '#bf7914', e)
    if (mapLayers.value.destinations) for (const [id, target] of Object.entries(navTargets.value)) { const p = destinationToWgs(target); if (p) addPoint('destination-' + id, p, `目的地 · ${target.name || id}`, '#7656c6') }
    if (mapLayers.value.tracks) {
      let segment = [], index = 0
      const flush = () => { if (segment.length >= 2) source.entities.add({ id: 'track-' + index++, polyline: { positions: C.Cartesian3.fromDegreesArray(segment.flatMap(p => [Number(p.longitude), Number(p.latitude)])), width: 3, material: C.Color.fromCssColorString('#df9c25'), clampToGround: true } }); segment = [] }
      for (const p of trackPoints.value) { if (inView(p)) segment.push(p); else flush() } flush()
    }
    if (mapLayers.value.geofences) for (const fence of activeGeofences.value) {
      if (String(fence.id) === String(activeMapArea.value?.id)) continue
      const color = C.Color.fromCssColorString(fence.type === 'DANGER' ? '#df425c' : fence.type === 'SAFE' ? '#149e7c' : '#1677ff'), points = fencePoints(fence)
      if (fence.shapeType === 'POLYGON' && points.length >= 3) source.entities.add({ id: 'fence-' + fence.id, polygon: { hierarchy: C.Cartesian3.fromDegreesArray(points.flat()), material: color.withAlpha(.22) }, polyline: { positions: C.Cartesian3.fromDegreesArray([...points, points[0]].flat()), width: 2, material: color, clampToGround: true } })
      else if (fence.shapeType !== 'POLYGON' && validPosition(fence) && Number(fence.radiusMeters) > 0) source.entities.add({ id: 'fence-' + fence.id, position: C.Cartesian3.fromDegrees(Number(fence.longitude), Number(fence.latitude)), ellipse: { semiMajorAxis: Number(fence.radiusMeters), semiMinorAxis: Number(fence.radiusMeters), material: color.withAlpha(.24) } })
    }
    if (picked.value) addPoint('picked-destination', picked.value, '待确认目的地', '#7656c6')
    if (firstCorner.value) addPoint('region-first-corner', firstCorner.value, '范围第一角点', '#53cfe3')
    if (area.value) {
      const r = area.value
      source.entities.add({ id: 'task-region-boundary', polyline: { positions: C.Cartesian3.fromDegreesArray([r.west, r.south, r.east, r.south, r.east, r.north, r.west, r.north, r.west, r.south]), width: 2, material: new C.PolylineDashMaterialProperty({ color: C.Color.fromCssColorString('#53cfe3'), dashLength: 16 }), clampToGround: true } })
    }
  } finally { source.entities.resumeEvents(); requestRender() }
}
function setPoint(point) {
  if (!validPosition(point)) { error.value = '请输入有效 WGS84 经纬度；不支持极区或空定位'; return false }
  if (workingBounds.value && !containsPosition(workingBounds.value, point)) { error.value = '目的地不在当前任务区及缓冲区内，请先切换或调整任务范围。'; return false }
  error.value = ''
  picked.value = { longitude: Number(point.longitude), latitude: Number(point.latitude) }
  longitude.value = picked.value.longitude.toFixed(6); latitude.value = picked.value.latitude.toFixed(6)
  picking.value = false; renderObjects(); return true
}
function setManualPoint() { if (setPoint({ longitude: longitude.value, latitude: latitude.value })) fly(picked.value, 4000) }
function prepareTask() {
  if (!picked.value || !targetName.value.trim()) return
  mapDestinationDraft.value = { ...pickedDestination(picked.value.longitude, picked.value.latitude), name: targetName.value.trim().slice(0, 100), address: 'Cesium 三维地图选点（WGS84 转 GCJ-02）' }
  if (activeMapArea.value) missionAreaFenceId.value = activeMapArea.value.id
  view.value = 'mission'
}
function clearPoint() { picked.value = null; picking.value = false; renderObjects() }
function cancelPicking() { picking.value = false; drawingRegion.value = false; firstCorner.value = null; renderObjects() }
function openPanel(name) { panel.value = panel.value === name ? '' : name; cancelPicking(); error.value = ''; if (name === 'camera') syncCamera() }
function startRegion() { drawingRegion.value = true; picking.value = false; firstCorner.value = null; panel.value = 'region'; renderObjects() }
function copyArea() { if (area.value) regionDraft.value = { ...area.value } }
function saveRegion() {
  error.value = ''
  try { validateRegion(regionDraft.value); if (!regionName.value.trim()) throw new Error('请输入区域名称'); regionConfirmation.value = true }
  catch (e) { error.value = e.message }
}
async function confirmSaveRegion() {
  if (!regionConfirmation.value || mapRegionSaving.value) return
  error.value = ''
  try {
    const bounds = validateRegion(regionDraft.value)
    regionConfirmation.value = false
    await saveMapRegion(regionName.value, bounds); cancelPicking(); reset()
  } catch (e) { error.value = e.message || '区域保存失败，请重试' }
}
function useArea(event) { viewingAreaFenceId.value = event.target.value || null; cancelPicking(); error.value = '' }
function updateBounds() {
  if (!viewer) return
  const r = workingBounds.value
  viewer.scene.globe.cartographicLimitRectangle = r ? C.Rectangle.fromDegrees(r.west, r.south, r.east, r.north) : C.Rectangle.MAX_VALUE
  const point = centre()
  if (point) {
    const transform = C.Transforms.eastNorthUpToFixedFrame(C.Cartesian3.fromDegrees(point.longitude, point.latitude))
    const direction = C.Matrix4.multiplyByPointAsVector(transform, new C.Cartesian3(.5, .4, -.8), new C.Cartesian3())
    viewer.scene.light = new C.DirectionalLight({ direction: C.Cartesian3.normalize(direction, direction), intensity: 1.7 })
  }
  viewer.scene.screenSpaceCameraController.maximumZoomDistance = r ? Math.max(3000, Math.max(...Object.values(regionDimensions(r))) * 3) : 20000000
  renderObjects(); renderPlaces(); requestRender()
}
function loadBufferPreference() {
  try { const stored = window.localStorage.getItem('juhang-map-buffer-' + (demoMode ? 'demo-' : 'live-') + activeMapArea.value?.id); const value = Number(stored); bufferMetres.value = stored && [500, 1000, 2000, 5000].includes(value) ? value : 1000 } catch { bufferMetres.value = 1000 }
}
watch([deviceRows, events, activeGeofences, trackPoints, navTargets, mapLayers], renderObjects, { deep: true })
watch(selectedMapEvent, point => { renderObjects(); if (inView(point)) fly(point, 3500); else if (validPosition(point)) error.value = '此事件在当前区域外，请切换任务范围查看。' })
watch([contours, contourSpacing], toggleContours)
watch(terrainTint, toggleContours)
watch(area, () => {
  loadBufferPreference(); copyArea(); updateBounds(); reset(); if (ready.value) connectResources()
  // 选中任务范围后立刻把"在线地形授权"摆到面前：否则范围有了、地形还是平的，
  // 用户会以为加载失败。每次会话只主动问一次，之后走引导卡片与资源面板。
  if (ready.value && area.value && !onlineAllowed.value && !onlinePrompted) { onlinePrompted = true; onlineConfirmation.value = true }
}, { deep: true })
watch(bufferMetres, () => { try { window.localStorage.setItem('juhang-map-buffer-' + (demoMode ? 'demo-' : 'live-') + activeMapArea.value?.id, String(bufferMetres.value)) } catch {} updateBounds(); if (ready.value) connectResources() })
watch(displayMode, () => { if (ready.value) connectImagery() })
watch([places, workingBounds], renderPlaces, { deep: true })
watch([showPlaces, selectedPlace], scheduleLabels)
watch(terrainExaggeration, value => {
  if (!viewer || viewer.isDestroyed()) return
  viewer.scene.verticalExaggeration = Number(value)
  scheduleLabels(); requestRender()
})
async function connectResources() {
  if (!viewer || stopped) return
  const run = ++epoch
  connecting.value = true
  openTerrain?.dispose(); removeTerrainError?.(); removeTerrainError = null
  terrainFailed.value = false; hasNormals.value = false; error.value = ''; terrainState.value = '等待高程'; highestLevel = 0; tileErrors = 0
  try {
    const customUrl = mapResourceUrl(String(import.meta.env.VITE_CESIUM_TERRAIN_URL || '').trim(), window.location.origin, onlineAllowed.value)
    if (!workingBounds.value) { viewer.terrainProvider = new C.EllipsoidTerrainProvider(); terrainFailed.value = true; terrainState.value = '请先设置任务范围' }
    else if (customUrl || (ionToken && onlineAllowed.value === true)) {
      const provider = customUrl ? await C.CesiumTerrainProvider.fromUrl(customUrl, { requestVertexNormals: true }) : await C.CesiumTerrainProvider.fromIonAssetId(1, { accessToken: ionToken, requestVertexNormals: true })
      if (stopped || run !== epoch) return
      viewer.terrainProvider = provider
      hasNormals.value = provider.hasVertexNormals === true
      removeTerrainError = provider.errorEvent.addEventListener(() => { if (run === epoch) tileFailed() })
      terrainState.value = hasNormals.value ? '配置地形 · 支持山体光照' : '配置地形 · 无表面法线'
    } else if (onlineAllowed.value === true) {
      const module = await import('../utils/terrainProvider.js')
      if (stopped || run !== epoch) return
      const bounds = { ...workingBounds.value }
      openTerrain = module.openTerrainProvider({ onlineAllowed: onlineAllowed.value, getBounds: () => bounds, onTile(level, stats) { if (!stopped && run === epoch && !terrainFailed.value) { cacheStats.value = stats; highestLevel = Math.max(highestLevel, level); terrainState.value = '公开 DEM · 法线光照 · L' + highestLevel; scheduleLabels(); requestRender() } }, onError() { if (run === epoch) tileFailed() } })
      viewer.terrainProvider = openTerrain.provider
      hasNormals.value = true
    } else { viewer.terrainProvider = new C.EllipsoidTerrainProvider(); terrainState.value = '未启用高程 · 平面素模'; terrainFailed.value = true }
    await connectImagery()
    toggleContours(); requestRender()
  } catch { if (run === epoch) terrainError() }
  finally { if (run === epoch) connecting.value = false }
}
async function connectImagery() {
  if (!viewer || stopped) return
  const run = ++imageryEpoch, mode = displayMode.value
  try {
    const imageUrl = mapResourceUrl(configuredImagery, window.location.origin, onlineAllowed.value)
    const imageryUrl = displayMode.value === 'imagery' ? imageUrl : (displayMode.value === 'roads' && demoMode && onlineAllowed.value === true ? String(import.meta.env.VITE_CESIUM_ROADS_URL || 'https://tile.openstreetmap.org/{z}/{x}/{y}.png') : '')
    viewer.imageryLayers.removeAll()
    imageryState.value = hasImagery ? '影像未显示' : '卫星影像尚未配置'
    if (imageryUrl) {
      const provider = new C.UrlTemplateImageryProvider({ url: imageryUrl, maximumLevel: 18, credit: new C.Credit(displayMode.value === 'roads' ? '© <a href="https://www.openstreetmap.org/copyright" target="_blank" rel="noopener noreferrer">OpenStreetMap contributors</a>' : String(import.meta.env.VITE_CESIUM_IMAGERY_CREDIT || '配置影像（部署前核对授权）'), true) })
      provider.errorEvent.addEventListener(() => { if (!stopped && run === imageryEpoch) { imageryState.value = '影像加载受限'; error.value = '影像连接失败；可切回立体地形。' } })
      viewer.imageryLayers.addImageryProvider(provider); imageryState.value = displayMode.value === 'roads' ? 'OSM 道路参考' : '配置影像已接入'
    } else if (displayMode.value === 'imagery' && ionToken && ionImagery > 0 && onlineAllowed.value === true) {
      try {
        const provider = await C.IonImageryProvider.fromAssetId(ionImagery, { accessToken: ionToken })
        if (stopped || run !== imageryEpoch || mode !== displayMode.value) return
        viewer.imageryLayers.addImageryProvider(provider); imageryState.value = '配置影像已接入'
      } catch { if (run === imageryEpoch) { imageryState.value = '影像服务不可用'; error.value = '影像连接失败；真实高程保持可用，可切回立体地形。' } }
    }
    toggleContours(); requestRender()
  } catch { if (run === imageryEpoch) { imageryState.value = '影像配置无效'; error.value = '请检查影像 URL 或权限；高程不受影响。' } }
}
function enableOnline() {
  if (!onlineAllowed.value) { onlineConfirmation.value = true; return }
  connectResources()
}
function confirmOnline() {
  if (!onlineConfirmation.value) return
  onlineConfirmation.value = false
  onlineAllowed.value = true
  try { window.sessionStorage.setItem(ONLINE_CONSENT_KEY, '1') } catch {}
  connectResources()
}
function disableOnline() {
  ++epoch; ++imageryEpoch; connecting.value = false; hasNormals.value = false; onlinePrompted = true
  openTerrain?.dispose(); removeTerrainError?.(); removeTerrainError = null
  onlineAllowed.value = false; terrainFailed.value = true; terrainState.value = '已停用在线地形 · 椭球素模'; imageryState.value = '无底图'; error.value = ''
  try { window.sessionStorage.removeItem(ONLINE_CONSENT_KEY) } catch {}
  if (viewer) { viewer.terrainProvider = new C.EllipsoidTerrainProvider(); viewer.imageryLayers.removeAll(); toggleContours(); requestRender() }
}
onMounted(async () => {
  try {
    window.CESIUM_BASE_URL = `${import.meta.env.BASE_URL}cesium/`
    C = await import('cesium')
    if (stopped) return
    C.Ion.defaultAccessToken = '' // No SDK example token, default Ion or Bing requests.
    viewer = new C.Viewer(container.value, { baseLayer: false, terrainProvider: new C.EllipsoidTerrainProvider(), baseLayerPicker: false, geocoder: false, animation: false, timeline: false, homeButton: false, sceneModePicker: false, navigationHelpButton: false, fullscreenButton: false, infoBox: false, selectionIndicator: false, requestRenderMode: true, maximumRenderTimeChange: Infinity, shouldAnimate: false })
    viewer.resolutionScale = Math.min(1, 1.5 / window.devicePixelRatio)
    viewer.scene.globe.maximumScreenSpaceError = 2; viewer.scene.globe.depthTestAgainstTerrain = true
    viewer.scene.verticalExaggeration = terrainExaggeration.value
    viewer.scene.backgroundColor = C.Color.fromCssColorString('#122330')
    viewer.scene.skyBox.show = false; viewer.scene.skyAtmosphere.show = false; viewer.scene.sun.show = false; viewer.scene.moon.show = false
    viewer.scene.globe.baseColor = C.Color.fromCssColorString('#c8d6c6')
    viewer.scene.screenSpaceCameraController.minimumZoomDistance = 120
    viewer.scene.screenSpaceCameraController.maximumZoomDistance = 20000000
    configureTerrainCamera(viewer.scene.screenSpaceCameraController, C, reducedMotion())
    viewer.cesiumWidget.screenSpaceEventHandler.removeInputAction(C.ScreenSpaceEventType.LEFT_DOUBLE_CLICK)
    source = new C.CustomDataSource('rescue-wgs84'); await viewer.dataSources.add(source)
    placeSource = new C.CustomDataSource('geographic-names'); await viewer.dataSources.add(placeSource)
    if (stopped) return
    loadConfiguredPlaces()
    loadBufferPreference(); copyArea(); updateBounds(); await connectResources()
    if (stopped) return
    handler = new C.ScreenSpaceEventHandler(viewer.scene.canvas)
    handler.setInputAction(click => {
      if (!picking.value && !drawingRegion.value) { const entity = viewer.scene.pick(click.position)?.id, id = entity?.properties?.eventId?.getValue(viewer.clock.currentTime); const event = events.value.find(e => String(e.id) === id); if (event) focusEventOnMap(event); const placeId = entity?.properties?.placeId?.getValue(viewer.clock.currentTime); const place = visiblePlaces.value.find(p => p.id === placeId); if (place) { selectedPlace.value = place; panel.value = 'places' } return }
      const ray = viewer.camera.getPickRay(click.position), point = ray && viewer.scene.globe.pick(ray, viewer.scene)
      if (!point) { error.value = '没有选中地面，请点击地图地表'; return }
      const p = C.Cartographic.fromCartesian(point)
      const position = { longitude: C.Math.toDegrees(p.longitude), latitude: C.Math.toDegrees(p.latitude) }
      if (drawingRegion.value) {
        if (!firstCorner.value) { firstCorner.value = position; renderObjects() }
        else try { regionDraft.value = boundsFromCorners(firstCorner.value, position); drawingRegion.value = false; firstCorner.value = null; renderObjects() } catch (e) { error.value = e.message }
      } else setPoint(position)
    }, C.ScreenSpaceEventType.LEFT_CLICK)
    viewer.camera.percentageChanged = .01
    removeCameraChanged = viewer.camera.changed.addEventListener(() => { const height = viewer.camera.positionCartographic.height; contourSpacing.value = height > 8000 ? 500 : height > 3000 ? 200 : 100; syncCamera(); scheduleLabels() })
    removeTilesChanged = viewer.scene.globe.tileLoadProgressEvent.addEventListener(scheduleLabels)
    ready.value = true; status.value = demoMode ? '演示业务坐标 · 雁荡山真实地形参考' : '任务区域 · WGS84'
    renderObjects(); renderPlaces(); reset()
  } catch { if (!stopped) { error.value = '三维启动失败：请检查 WebGL 与同源地图配置，或切换高德二维。'; status.value = '三维不可用' } }
})
onBeforeUnmount(() => { stopped = true; ++epoch; ++imageryEpoch; ++placesEpoch; placesController?.abort(); clearTimeout(labelTimer); openTerrain?.dispose(); removeTerrainError?.(); removeCameraChanged?.(); removeTilesChanged?.(); handler?.destroy(); if (viewer && !viewer.isDestroyed()) viewer.destroy(); viewer = null; source = null; placeSource = null })
</script>

<template>
  <div class="terrain-workspace">
    <div ref="container" class="terrain-canvas" aria-label="Cesium 三维救援地形地图" @contextmenu.prevent></div>
    <div class="terrain-tools" aria-label="地图工具">
      <div class="region-heading"><small>MISSION TERRAIN</small><strong>{{ areaLabel }}</strong></div>
      <div class="terrain-mode" role="group" aria-label="地图呈现模式"><button :aria-pressed="displayMode === 'relief'" @click="displayMode = 'relief'">立体地形</button><button :disabled="!hasImagery" :title="hasImagery ? '显示授权影像' : '尚未配置授权影像服务'" :aria-pressed="displayMode === 'imagery'" @click="displayMode = 'imagery'">影像底图</button><button v-if="demoMode" :aria-pressed="displayMode === 'roads'" @click="displayMode = 'roads'">道路参考</button></div>
      <div class="terrain-primary-actions"><button :disabled="!ready" @click="reset">返回任务区</button><button :disabled="!ready" :aria-expanded="panel === 'camera'" @click="openPanel('camera')">自由视角</button><button :aria-expanded="panel === 'places'" @click="openPanel('places')">地名</button><button :aria-expanded="panel === 'region'" @click="openPanel('region')">设置范围</button><button :disabled="!ready" :aria-expanded="panel === 'destination'" @click="openPanel('destination')">目的地</button><button :aria-expanded="panel === 'analysis'" @click="openPanel('analysis')">分析 / 资源</button></div>
    </div>
    <dialog ref="confirmationDialog" class="map-confirmation" :aria-label="onlineConfirmation ? '在线地图隐私提示' : '确认保存任务范围'" @cancel="onlineConfirmation = false; regionConfirmation = false">
      <strong>{{ onlineConfirmation ? '启用在线地图资源？' : '保存区域并选入任务草稿？' }}</strong>
      <p v-if="onlineConfirmation">Mapzen（AWS）、Cesium ion（如已配置）及配置影像服务会收到瓦片请求，可推知大致查看区域。不会发送账号、设备标识或事件内容。区域相关父瓦片可能覆盖更大范围。</p>
      <p v-else>保存「{{ regionName }}」；不会发送设备指令或修改摄像头配置。{{ demoMode ? '演示区域仅保存在本浏览器会话。' : '在下发任务时记录区域关联。' }}</p>
      <div class="panel-actions"><button @click="onlineConfirmation = false; regionConfirmation = false">取消</button><button v-if="onlineConfirmation" @click="confirmOnline">确认启用在线资源</button><button v-else :disabled="mapRegionSaving" @click="confirmSaveRegion">确认保存区域</button></div>
    </dialog>
    <section v-if="panel === 'camera'" class="terrain-panel camera-panel" aria-label="自由视角设置">
      <header><strong>自由视角</strong><button aria-label="关闭自由视角" @click="panel = ''">×</button></header>
      <p>左键移动 · 右键环绕 / 俯仰 · 滚轮缩放<br>Ctrl＋左键亦可环绕；Shift＋左键调整朝向。</p>
      <label>环绕方位 <output>{{ cameraHeading }}°</output><input v-model.number="cameraHeading" type="range" min="0" max="360" step="1" @change="adjustCamera()"></label>
      <label>俯仰角度 <output>{{ cameraPitch }}°</output><input v-model.number="cameraPitch" type="range" min="-90" max="-5" step="1" @change="adjustCamera()"></label>
      <div class="panel-actions"><button @click="adjustCamera(cameraHeading - 30, cameraPitch)">向左环绕</button><button @click="adjustCamera(cameraHeading + 30, cameraPitch)">向右环绕</button><button @click="adjustCamera(cameraHeading, cameraPitch - 10)">更俯视</button><button @click="adjustCamera(cameraHeading, cameraPitch + 10)">更平视</button></div>
      <div class="panel-divider"></div><div class="panel-actions"><button @click="nadir">正俯视</button><button @click="reset">恢复任务斜视</button></div>
      <p>360° 环绕；正俯视至低角度斜视。保持地表上方；碰撞校验依赖已加载高程。</p>
    </section>
    <section v-if="panel === 'places'" class="terrain-panel" aria-label="地名与地标">
      <header><strong>地名与地标</strong><button aria-label="关闭地名面板" @click="panel = ''">×</button></header>
      <label class="checkbox-label"><input v-model="showPlaces" type="checkbox">显示地名 · 当前范围 {{ visiblePlaces.length }} 个</label>
      <p>按当前范围自动筛选，缩远时优先显示山峰与聚落，避免文字堆叠。正式部署可配置一次同源地名库，无须逐次导入。</p>
      <div class="place-list"><button v-for="place in visiblePlaces" :key="place.id" :aria-pressed="selectedPlace?.id === place.id" @click="selectPlace(place)">{{ place.name }}<small>{{ place.kind === 'peak' ? '山峰' : place.kind === 'settlement' ? '聚落' : '地标' }}</small></button></div>
      <p v-if="!visiblePlaces.length">本范围没有已接入的地名，需导入覆盖该区域的资料；不会生成虚构标注。</p>
      <template v-if="selectedPlace"><div class="panel-divider"></div><strong>{{ selectedPlace.name }}</strong><p>{{ selectedPlace.longitude.toFixed(6) }}, {{ selectedPlace.latitude.toFixed(6) }} · WGS84<br>{{ selectedPlace.source }}</p><a v-if="selectedPlace.sourceUrl" :href="selectedPlace.sourceUrl" target="_blank" rel="noopener noreferrer">查看地名来源</a><div class="panel-actions"><button @click="selectPlace(selectedPlace, true)">选作待确认目的地</button></div></template>
      <div class="panel-divider"></div><label>导入本地地名 GeoJSON<input type="file" accept=".json,.geojson,application/geo+json,application/json" @change="importPlaces"></label><p>WGS84 点，名称和来源必填；最多 2000 点 / 1 MiB。仅本地图会话，不上传，不自动下发任务。</p><p v-if="placeMessage" role="status">{{ placeMessage }}</p>
    </section>
    <section v-if="panel === 'region'" class="terrain-panel" aria-label="任务范围设置">
      <header><strong>任务范围</strong><button aria-label="关闭范围设置" @click="panel = ''; cancelPicking()">×</button></header>
      <label>查看已保存区域<select :value="viewingAreaFenceId ?? activeMapArea?.id ?? ''" @change="useArea"><option value="">当前任务区域</option><option v-for="item in selectableAreas" :key="item.id" :value="item.id">{{ item.name }}</option></select></label>
      <label>周边缓冲<select v-model.number="bufferMetres"><option :value="500">500 米</option><option :value="1000">1 公里</option><option :value="2000">2 公里</option><option :value="5000">5 公里</option></select></label>
      <p>青色虚线为任务范围，周边保留地形。缓冲仅是本机显示偏好，不改变警戒围栏。</p><div class="panel-divider"></div>
      <label>新区域名称<input v-model="regionName" maxlength="80"></label><div class="panel-actions"><button :disabled="!ready" :aria-pressed="drawingRegion" @click="drawingRegion ? cancelPicking() : startRegion()">{{ drawingRegion ? '取消圈选' : '点选两个角点' }}</button><button @click="copyArea">填入当前范围</button></div>
      <p v-if="drawingRegion">{{ firstCorner ? '再点一个对角，形成矩形。' : '先在地面选择第一个角点。' }}</p>
      <form @submit.prevent="saveRegion"><div class="coordinate-grid"><label>西边界<input v-model="regionDraft.west" type="number" step="any" required></label><label>东边界<input v-model="regionDraft.east" type="number" step="any" required></label><label>南边界<input v-model="regionDraft.south" type="number" step="any" required></label><label>北边界<input v-model="regionDraft.north" type="number" step="any" required></label></div><p>WGS84；每边 100 米至 50 公里。保存后选入任务草稿，确认下发时保存任务关联。</p><button class="panel-submit" :disabled="mapRegionSaving">{{ mapRegionSaving ? '保存中…' : '保存区域并选入任务' }}</button></form>
      <p v-if="mapRegionMessage" role="status">{{ mapRegionMessage }}</p>
    </section>
    <section v-if="panel === 'analysis'" class="terrain-panel" aria-label="地形分析与资源设置">
      <header><strong>地形分析与资源</strong><button aria-label="关闭地形分析" @click="panel = ''">×</button></header>
      <label>地形视觉倍率 <output>×{{ terrainExaggeration.toFixed(2) }}</output><input v-model.number="terrainExaggeration" :disabled="!ready || terrainFailed" type="range" min="1" max="2" step="0.25"></label><p>默认真实比例；增强只影响显示，不改变高程数值。</p>
      <label class="checkbox-label"><input v-model="contours" :disabled="terrainFailed || displayMode !== 'relief'" type="checkbox">稀疏等高线 · 当前 {{ contourSpacing }} 米</label><p>间隔随视角调整，仅用于立体地形模式；默认关闭。</p>
      <div class="panel-actions"><button :disabled="!ready" @click="nadir">正俯视</button><button :disabled="!ready" @click="reset">山体斜视</button></div><div class="panel-divider"></div>
      <p>{{ terrainState }}<br>{{ imageryState }}</p><p v-if="!hasImagery">卫星影像尚未配置，不会把道路图标成卫星影像。可接入授权 XYZ / WMTS 影像或自有 Cesium ion 账号。</p>
      <p v-if="cacheStats">DEM 内存缓存：{{ cacheStats.entries }} 块 / {{ (cacheStats.bytes / 1048576).toFixed(1) }} MiB；累计复用 {{ cacheStats.hits }} 次。最多 96 块，1 小时过期；刷新清空，不是离线包。</p>
      <div class="panel-actions"><button :disabled="!ready || connecting" @click="enableOnline">{{ connecting ? '连接中…' : onlineAllowed ? '重试地图资源' : '手动启用在线资源' }}</button><button v-if="onlineAllowed" @click="disableOnline">停用在线资源</button></div>
      <p>裁剪不等于离线。在线模式仍会加载覆盖任务区的父级瓦片；本地区域数据包需另行制作。</p>
    </section>
    <details v-if="panel === 'destination'" class="point-editor terrain-panel" open>
      <summary>目的地 / 坐标定位</summary><p>点击地面或输入 WGS84。确认后进入原任务表单，不会立即下发。</p>
      <div class="panel-actions"><button :disabled="!ready" :aria-pressed="picking" @click="picking = !picking">{{ picking ? '取消选点' : '地图选点' }}</button><button @click="panel = ''; cancelPicking()">关闭</button></div>
      <form @submit.prevent="setManualPoint"><label>经度<input v-model="longitude" type="number" step="any" min="-180" max="180" required></label><label>纬度<input v-model="latitude" type="number" step="any" min="-85" max="85" required></label><button :disabled="!ready">定位 / 选取</button></form>
      <template v-if="picked"><label>地点名称<input v-model="targetName" maxlength="100"></label><div class="point-actions"><button :disabled="!targetName.trim()" @click="prepareTask">带入任务表单</button><button @click="clearPoint">清除选点</button></div></template>
    </details>
    <div class="camera-controls" role="group" aria-label="地图缩放"><button :disabled="!ready" aria-label="放大地图" @click="zoom(1)">＋</button><button :disabled="!ready" aria-label="缩小地图" @click="zoom(-1)">－</button></div>
    <div v-if="guide && guideDismissed !== guide.key" class="resource-prompt" role="status"><span>{{ guide.text }}<small>{{ guide.hint }}</small></span><button v-for="action in guide.actions" :key="action.label" :disabled="!ready" @click="action.run()">{{ action.label }}</button><button class="prompt-dismiss" aria-label="关闭提示" @click="guideDismissed = guide.key">×</button></div>
    <div class="terrain-status" role="status"><strong>{{ status }}</strong><span>{{ terrainState }}<template v-if="dimensions"> · {{ (dimensions.width / 1000).toFixed(1) }} × {{ (dimensions.height / 1000).toFixed(1) }} km</template></span><small>{{ terrainExaggeration > 1 ? `视觉倍率 ×${terrainExaggeration.toFixed(2)}；` : '' }}历史 DEM 不代表路线可通行或信号覆盖。</small><small v-if="outsideDevices">{{ outsideDevices }} 台已定位设备在当前区域外；未从设备列表移除。</small><span v-if="places.some(p => p.source.includes('OpenStreetMap'))" class="place-credit">地名 © <a href="https://www.openstreetmap.org/copyright" target="_blank" rel="noopener noreferrer">OpenStreetMap contributors</a> · <a href="https://opendatacommons.org/licenses/odbl/1-0/" target="_blank" rel="noopener noreferrer">ODbL</a></span></div>
    <div v-if="error" class="terrain-error" role="alert"><span>{{ error }}</span><button @click="error = ''">关闭</button><button @click="emit('fallback')">高德二维</button></div>
  </div>
</template>

<style scoped>
.place-list{display:grid;gap:6px}.place-list button{display:flex;justify-content:space-between;align-items:center;text-align:left;gap:12px}.place-list small{color:var(--map-muted)}.terrain-panel a,.place-credit a{color:#8ce8f1;text-decoration:underline}.place-credit a{pointer-events:auto}.terrain-panel input[type=file]{font-size:12px;max-width:100%}
.camera-panel .panel-actions{display:grid;grid-template-columns:1fr 1fr}.camera-panel label{grid-template-columns:1fr auto;margin:8px 0}.camera-panel label input{grid-column:1/-1}.camera-panel .panel-divider{margin:10px 0}
.map-confirmation{margin:0;position:fixed!important;top:20vh!important;max-height:70dvh;overflow-y:auto}.map-confirmation::backdrop{background:#06131d99;backdrop-filter:blur(3px)}
.map-confirmation{position:absolute;z-index:20;top:100px;left:50%;transform:translateX(-50%);box-sizing:border-box;width:460px;max-width:calc(100% - 24px);padding:20px;border:1px solid #71d7e6;border-radius:12px;background:#102635;color:#eaf4fa;box-shadow:0 16px 80px #0009}.map-confirmation strong{font-size:16px}.map-confirmation p{font-size:13px;line-height:1.8;color:#b6cbd5}
</style>

<style scoped>
.terrain-workspace,.terrain-canvas{position:absolute;inset:0;min-width:0;background:#172733}.terrain-tools{position:absolute;z-index:4;top:14px;left:14px;right:14px;display:flex;align-items:center;flex-wrap:wrap;gap:7px;padding:7px 9px;border:1px solid #9bd5e04a;border-radius:12px;background:linear-gradient(110deg,#0d1f2bea,#123044e8);color:#edf8fa;box-shadow:0 12px 32px #06131d55;backdrop-filter:blur(16px) saturate(125%);font-size:12px}.tool-group{display:flex;align-items:center;gap:5px;padding:2px 7px;border-right:1px solid #d7edf129}.tool-group:last-child{border:0}.tool-group>b{margin-right:3px;color:#7ed6e6;font-size:11px;white-space:nowrap}.terrain-workspace button{min-height:34px;border:1px solid #78aab447;border-radius:7px;background:#d6f5ff0c;color:#e4f4f7;padding:5px 10px;font-size:12px;cursor:pointer}.terrain-workspace button:hover,.terrain-workspace button[aria-pressed=true]{background:#16b9d434;border-color:#57d9e8;color:#fff}.terrain-workspace button:disabled{opacity:.5;cursor:not-allowed}.terrain-workspace :is(button,input,summary):focus-visible{outline:3px solid #4cdaed;outline-offset:2px}.terrain-tools label{display:flex;align-items:center;gap:6px;margin:0 3px;color:#dcecf0;font-size:11px;white-space:nowrap}.relief-control input{width:84px;accent-color:#42d0df}.relief-control output{min-width:44px;color:#75deeb;font:700 11px/1 ui-monospace,monospace}.toggle-control input{width:14px;height:14px;accent-color:#42d0df}.point-editor{position:absolute;z-index:4;left:14px;top:78px;width:285px;padding:10px 12px;border:1px solid #95c6d052;border-radius:10px;background:#0d2233e8;color:#e4f4f7;font-size:12px;box-shadow:0 12px 32px #06131d45;backdrop-filter:blur(16px)}.point-editor summary{cursor:pointer;font-weight:600;min-height:24px;color:#f0fbfc}.point-editor p{margin:6px 0 10px;line-height:1.5;color:#a9c3cc}.point-editor form{display:grid;grid-template-columns:1fr 1fr;gap:8px}.point-editor form>button{grid-column:1/-1}.point-editor label{display:grid;gap:5px;margin:5px 0}.point-editor input{width:100%;min-width:0;box-sizing:border-box;padding:7px;border:1px solid #52768a;border-radius:6px;background:#091a27;color:#eefbfc;font-size:12px}.point-actions{display:flex;gap:6px;margin-top:8px}.point-actions button:first-child{background:#087e96;color:#fff;border-color:#2ac5d8}.terrain-status{position:absolute;z-index:3;bottom:50px;left:14px;max-width:min(500px,calc(100% - 28px));display:grid;gap:3px;padding:9px 12px;border-radius:9px;border:1px solid #9bd5e03d;background:#0c2232e8;color:#edf8fa;font-size:12px;box-shadow:0 9px 26px #06131d42;backdrop-filter:blur(14px);pointer-events:none}.terrain-status span,.terrain-status small{font-size:11px;color:#bed5dc}.terrain-status strong{color:#68d7e6}.terrain-error{position:absolute;z-index:5;left:14px;right:14px;bottom:130px;display:flex;align-items:center;gap:12px;padding:10px 12px;border:1px solid #f3bc64;border-radius:10px;background:#2e2619ed;color:#ffe4ad;font-size:12px;backdrop-filter:blur(12px)}.terrain-error span{flex:1}.terrain-canvas :deep(.cesium-widget-credits){bottom:3px!important;left:8px;max-width:calc(100% - 16px);background:#0c2232d9;color:#e8f4f5;padding:3px 5px;border-radius:4px;font-size:10px}.terrain-canvas :deep(.cesium-widget-credits a){color:#a8e3eb}.terrain-canvas :deep(.cesium-viewer-bottom){left:0;right:0}
@media(max-width:1120px){.terrain-tools{right:auto;max-width:min(760px,calc(100% - 28px))}.tool-group{flex-wrap:wrap}.tool-group--terrain{max-width:100%}}
@media(max-width:720px){.terrain-tools{top:8px;left:8px;right:8px;max-width:none;gap:3px;padding:6px}.tool-group{gap:4px;padding:2px 4px}.tool-group--terrain{order:3;width:100%;border-top:1px solid #d7edf129;border-right:0;padding-top:5px}.relief-control{flex:1}.relief-control input{flex:1;max-width:130px}.terrain-tools button{min-height:32px;padding:4px 7px;font-size:11px}.point-editor{left:8px;top:152px;width:240px}.terrain-status{left:8px;bottom:52px}.terrain-status small{display:none}}
</style>
<style scoped>
.terrain-workspace{--map-panel:#102635f2;--map-text:#eaf4fa;--map-muted:#b6cbd5;--map-accent:#71d7e6;--map-line:#426171;background:#122330;color:var(--map-text);font-size:13px}.terrain-tools{top:12px;left:12px;right:12px;max-width:none;gap:12px;padding:10px 12px;border-color:var(--map-line);background:var(--map-panel)}.region-heading{min-width:150px;flex:1}.region-heading small{display:block;font:600 10px/1.3 ui-monospace,monospace;letter-spacing:.12em;color:var(--map-accent)}.region-heading strong{display:block;margin-top:3px;font-size:14px;overflow-wrap:anywhere}.terrain-mode,.terrain-primary-actions{display:flex;gap:4px;flex-wrap:wrap}.terrain-mode{padding:3px;border:1px solid var(--map-line);border-radius:9px;background:#091c28}.terrain-workspace button{min-height:36px;border-color:var(--map-line);background:#183747;color:var(--map-text);padding:6px 10px;font-size:13px}.terrain-mode button{border-color:transparent;background:transparent}.terrain-workspace button:hover,.terrain-workspace button[aria-pressed=true],.terrain-workspace button[aria-expanded=true]{background:#245567;border-color:var(--map-accent)}.terrain-panel{position:absolute;z-index:6;top:90px;left:12px;width:320px;max-width:calc(100% - 24px);max-height:calc(100% - 150px);overflow-y:auto;box-sizing:border-box;padding:14px;border:1px solid var(--map-line);border-radius:12px;background:var(--map-panel);box-shadow:0 12px 32px #07131e50}.terrain-panel header{display:flex;justify-content:space-between;align-items:center;gap:12px;margin-bottom:10px}.terrain-panel header strong{font-size:15px}.terrain-panel header button{min-width:36px;font-size:19px}.terrain-panel label{display:grid;gap:5px;margin:10px 0;color:var(--map-text);font-size:12px}.terrain-panel input,.terrain-panel select{box-sizing:border-box;width:100%;min-height:36px;min-width:0;padding:7px 8px;border:1px solid var(--map-line);border-radius:6px;background:#0b1e2b;color:var(--map-text);font:inherit}.terrain-panel input[type=range]{padding:0;accent-color:var(--map-accent)}.terrain-panel p{margin:9px 0;color:var(--map-muted);font-size:12px;line-height:1.6;overflow-wrap:anywhere}.coordinate-grid{display:grid;grid-template-columns:1fr 1fr;gap:8px}.coordinate-grid label{margin:8px 0}.panel-actions{display:flex;flex-wrap:wrap;gap:6px;margin:8px 0}.panel-divider{height:1px;background:var(--map-line);margin:15px 0}.panel-submit{width:100%;background:#17677d!important;border-color:var(--map-accent)!important}.terrain-panel .checkbox-label{display:flex;align-items:center;gap:8px}.checkbox-label input{width:16px;min-height:16px;accent-color:var(--map-accent)}.terrain-panel output{color:var(--map-accent)}.camera-controls{position:absolute;z-index:3;right:14px;bottom:86px;display:grid;gap:6px}.camera-controls button{width:40px;height:40px;font-size:21px;background:var(--map-panel)}.resource-prompt{position:absolute;z-index:3;top:100px;left:50%;transform:translateX(-50%);display:flex;align-items:center;gap:10px;padding:10px 14px;border-radius:10px;background:var(--map-panel);color:var(--map-text);font-size:13px}.terrain-status{background:var(--map-panel);border-color:var(--map-line);max-width:calc(100% - 82px)}.terrain-status strong{color:var(--map-accent)}.terrain-status span,.terrain-status small{font-size:12px;color:var(--map-muted)}
@media(max-width:1100px){.region-heading{flex:1 1 200px}.terrain-panel{top:132px;max-height:calc(100% - 192px)}.resource-prompt{top:145px}}
.resource-prompt{align-items:flex-start;border:1px solid var(--map-accent);box-shadow:0 12px 32px #07131e50;max-width:calc(100% - 24px)}
.resource-prompt>span{display:grid;gap:3px;text-align:left;line-height:1.5}
.resource-prompt small{color:var(--map-muted);font-size:11px;font-weight:400}
.resource-prompt>button:first-of-type{border-color:var(--map-accent);background:#1b4a5c}
.resource-prompt .prompt-dismiss{align-self:flex-start;min-height:auto;padding:1px 6px;border-color:transparent;background:transparent;color:var(--map-muted);font-size:16px;line-height:1.1}
.resource-prompt .prompt-dismiss:hover{border-color:var(--map-line);background:#245567;color:var(--map-text)}
@media(max-width:600px){.terrain-tools{top:8px;left:8px;right:8px;gap:6px;padding:8px}.region-heading{flex-basis:100%}.terrain-primary-actions button{font-size:12px;padding:5px 8px}.terrain-panel{top:190px;left:8px;max-width:calc(100% - 16px);max-height:calc(100% - 225px)}.terrain-status{left:8px;bottom:56px;padding:7px 9px}.terrain-status small{display:none}.terrain-error{flex-wrap:wrap}.terrain-error span{flex-basis:100%}.resource-prompt{top:190px;width:calc(100% - 50px);flex-wrap:wrap}}
</style>
