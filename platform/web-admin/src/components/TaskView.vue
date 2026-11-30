<script setup>
import { ref, computed, watch, onMounted, onBeforeUnmount } from 'vue'
import { useRescue } from '../composables/useRescue.js'
import AiActionButton from './AiActionButton.vue'
import { getSessionToken } from '../composables/useAuth.js'
const {
  missionContext, missionDraft, missionMessage, missionAreaFenceId,
  geofences, formatTime, clearMission, saveMission, missionTypeList, missionTargetOptions, targetLabelMap, missionTargetsLabel,
  filteredDeviceRows, deviceTypeFromId, deviceTypeLabel, sendNavigation, navigationFor, deviceRows, wgsToGcj,
  rescueTasks, finishRescueTask, deleteRescueTask, refresh, demoMode, navigationAction, mapDestinationDraft,
  showTaskRegion, mapRegionMessage, view, viewingAreaFenceId,
  deviceDisplayId,
} = useRescue()

const missionTypeMeta = {
  搜救: '人员、失联目标搜索', 消防: '火情侦察与现场协同', 医疗: '伤员定位与救护支援', 巡查: '区域巡检与风险排查',
  地震救援: '震后搜救与结构风险排查', 水域救援: '水面、岸线与落水目标', 山地救援: '山地路线与失联人员', 失联人员搜寻: '多设备协同定位搜寻',
}
const selectedTypeHint = computed(() => missionTypeMeta[missionDraft.missionType] || '按任务情景配置现场行动')
const targetCount = computed(() => missionDraft.detectTargets?.length || 0)

// ===================== 设立任务信息 + 救援地点下发（合并为一块） =====================
const navDeviceId = ref('')
const taskType = ref('搜救')
const taskScenario = ref('')
const taskConstraints = ref('')
const taskTargets = ref([])
const destName = ref('')
const destAddress = ref('')
const destLat = ref('')
const destLng = ref('')
watch(mapDestinationDraft, point => {
  if (!point) return
  destName.value = point.name; destAddress.value = point.address
  destLat.value = String(point.latitude); destLng.value = String(point.longitude)
  mapDestinationDraft.value = null
}, { immediate: true })
const navSending = ref(false)
const navError = ref('')
const navMessage = ref('')
const navReceipt = ref(null)
const receiptLabel = value => ({ PENDING: '已保存 · 等待发送', QUEUED: '设备离线 · 等待上线', SENT: '已发送 · 等待设备回执', ACKED: '设备已确认接收', TIMEOUT: '设备回执超时', FAILED: '下发或设备接收失败', UNVERIFIED: '旧记录 · 接收未验证' }[value] || '暂无请求')
let receiptTimer
async function loadReceipt() {
  const device = navDeviceId.value
  if (!device || demoMode) { navReceipt.value = null; return }
  const receipt = await navigationFor(device)
  if (device === navDeviceId.value) navReceipt.value = receipt
}
async function updateNavigation(action) {
  if (!navReceipt.value?.requestId || navSending.value) return
  if (action === 'cancel' && !confirm('取消当前目的地？设备离线时，取消请求将在上线后发送；保存取消不等于设备已清除目标。')) return
  navSending.value = true; navError.value = ''
  try { navReceipt.value = await navigationAction(navDeviceId.value, action, navReceipt.value.requestId); await refresh() }
  catch (error) { navError.value = error.message || '操作失败，请刷新后重试' }
  finally { navSending.value = false }
}
watch(navDeviceId, () => { navReceipt.value = null; loadReceipt() })
onMounted(() => { receiptTimer = setInterval(loadReceipt, 5000) })
onBeforeUnmount(() => { clearInterval(receiptTimer); clearTimeout(acTimer) })

// 搜索目的地并自动填充经纬度
const placeKeyword = ref('')
const placeResults = ref([])
const geocoding = ref(false)
const pendingDelete = ref(null)

function briefText(value) { return value || '未填写' }
function detectLabels(value) {
  if (!value) return ''
  return value.split(',').map(key => targetLabelMap[key.trim()] || key.trim()).filter(Boolean).join('、')
}
function rescueDeviceLabel(id) {
  return `${deviceTypeLabel(deviceTypeFromId(id))} · ${id ? deviceDisplayId(id) : '未指定设备'}`
}
async function finishTask(task) {
  if (task.status !== 'IN_PROGRESS') return
  try { await finishRescueTask(task.id); await refresh() } catch (error) { navError.value = `结束任务失败：${error.message || error}` }
}
function askDeleteTask(task) { pendingDelete.value = task }
function cancelDeleteTask() { pendingDelete.value = null }
async function confirmDeleteTask() {
  const task = pendingDelete.value
  pendingDelete.value = null
  if (!task) return
  try { await deleteRescueTask(task.id); await refresh() } catch (error) { navError.value = `删除记录失败：${error.message || error}` }
}

async function clearDispatch() {
  navDeviceId.value = ''
  taskType.value = '搜救'
  taskScenario.value = ''
  taskConstraints.value = ''
  taskTargets.value = []
  destName.value = ''
  destAddress.value = ''
  destLat.value = ''
  destLng.value = ''
  navError.value = ''
  navMessage.value = ''
  placeKeyword.value = ''
  placeResults.value = []
  // 一并清除右侧「当前任务」中已保存的后端简报数据，避免旧错误信息残留。
  if (missionContext.value.updatedAt) {
    try { await clearMission() } catch (e) {}
  }
}

async function searchPlaces(autoPick = false) {
  const kw = placeKeyword.value.trim()
  navError.value = ''
  placeResults.value = []
  if (!kw) return
  if (demoMode) { navError.value = '演示模式不请求真实地址服务，请手动填写目的地经纬度'; return }
  geocoding.value = true
  try {
    let url = `/api/geocode/search?keyword=${encodeURIComponent(kw)}`
    const dev = deviceRows.value.find(d => d.deviceId === navDeviceId.value)
    if (dev && isFinite(parseFloat(dev.longitude)) && isFinite(parseFloat(dev.latitude))) {
      const g = wgsToGcj(parseFloat(dev.longitude), parseFloat(dev.latitude))
      url += `&location=${g.lng.toFixed(6)},${g.lat.toFixed(6)}`
    }
    const token = getSessionToken()
    const resp = await fetch(url, { headers: token ? { Authorization: `Bearer ${token}` } : {} })
    if (!resp.ok) throw new Error(`地址搜索失败 (${resp.status})，请检查登录或地图服务`)
    const data = await resp.json()
    if (data.status !== 'ok') {
      if (autoPick) navError.value = data.message || '地址解析失败'
      return
    }
    const items = (data.results || []).filter(it => it.lng != null && it.lat != null).slice(0, 6)
    placeResults.value = items
    if (autoPick) {
      if (!items.length) { navError.value = '未找到带有效坐标的地点，请手动填写经纬度'; return }
      pickPlace(items[0])
    }
  } catch (e) {
    if (autoPick) navError.value = '地址搜索请求失败：' + (e.message || e)
  } finally {
    geocoding.value = false
  }
}

function pickPlace(p) {
  const { lng, lat } = p
  if (lng == null || lat == null) { navError.value = '该地点无有效坐标，请手动填写经纬度'; return }
  destName.value = p.name
  destAddress.value = p.address || ''
  destLng.value = String(lng)
  destLat.value = String(lat)
  placeResults.value = []
  placeKeyword.value = p.name
  navError.value = ''
}

let acTimer = null
function onPlaceInput() {
  const kw = placeKeyword.value.trim()
  if (acTimer) clearTimeout(acTimer)
  if (!kw) { placeResults.value = []; return }
  acTimer = setTimeout(() => { searchPlaces(false) }, 400)
}

async function sendRescuePlace() {
  navError.value = ''
  navMessage.value = ''
  if (!navDeviceId.value) { navError.value = '请先选择目标设备'; return }
  if (!taskScenario.value.trim()) { navError.value = '请填写任务名称 / 情景'; return }
  const lat = parseFloat(destLat.value)
  const lng = parseFloat(destLng.value)
  if (!destName.value || !isFinite(lat) || !isFinite(lng) || Math.abs(lat) > 90 || Math.abs(lng) > 180 || (lat === 0 && lng === 0)) {
    navError.value = '请填写目的地名称与有效经纬度（可在地图搜索后自动填充，或手动输入）'
    return
  }
  if (!confirm('确认保存救援地点并设立任务？识别情景会更新为全局配置，影响所有读取该配置的摄像头。设备接收/导航情况尚须回执与实机验证。')) return
  navSending.value = true
  try {
    const result = await sendNavigation(navDeviceId.value, {
      name: destName.value,
      address: destAddress.value,
      latitude: lat,
      longitude: lng,
      missionType: taskType.value,
      scenario: taskScenario.value,
      constraints: taskConstraints.value,
      detectTargets: taskTargets.value,
      areaFenceId: missionAreaFenceId.value,
    })
    navReceipt.value = result
    navMessage.value = `已保存 ${navDeviceId.value} 的目的地「${destName.value}」。${receiptLabel(result?.deliveryStatus)}；接收回执不代表到达或路线安全。`
    if (result?.missionContextUpdated === false) navMessage.value += '任务情景未更新，请重新保存配置后再核对摄像头。'
    await refresh()
    try { const t = await navigationFor(navDeviceId.value); if (!t) navMessage.value += '（后端未确认，请稍后刷新）' } catch (e) {}
  } catch (e) {
    navError.value = '下发失败：' + (e.message || e)
  } finally {
    navSending.value = false
  }
}
</script>

<template>
  <div class="view">
    <header class="topbar"><h2>任务管理</h2><small>设立任务情景与目的地；设备接收和导航以回执及实机验证为准</small></header>
    <section class="mission-layout">
      <article class="panel nav-panel">
        <div class="panel-head">
          <h3>设立任务 · 救援地点下发</h3>
          <small>填写任务信息并选择目的地，下发后自动生成搜救任务记录</small>
        </div>
        <form class="mission-grid" @submit.prevent="sendRescuePlace">
          <label class="span2">目标设备
            <select v-model="navDeviceId" :disabled="!filteredDeviceRows.length">
              <option v-if="!filteredDeviceRows.length" value="">暂无设备上报</option>
              <option v-for="device in filteredDeviceRows" :key="device.deviceId" :value="device.deviceId">
                {{ deviceTypeLabel(device.type) }} · {{ device.displayId }}
              </option>
            </select>
          </label>
          <label class="span2">任务类型
            <div class="mission-type-grid">
              <button v-for="t in missionTypeList()" :key="t" type="button" :class="{ active: taskType === t }" @click="taskType = t"><b>{{ t }}</b><small>{{ missionTypeMeta[t] }}</small></button>
            </div>
            <span class="mission-type-hint">{{ missionTypeMeta[taskType] }}</span>
          </label>
          <label class="span2">识别目标（决定摄像头触发哪些检测）
            <div class="target-check">
              <label v-for="t in missionTargetOptions" :key="t" class="target-opt"><input type="checkbox" :value="t" v-model="taskTargets"><span>{{ targetLabelMap[t] }}</span></label>
              <small class="hint">不勾选 = 不识别；当前为全局配置，影响所有读取任务情景的摄像头</small>
            </div>
          </label>
          <label class="span2">任务名称 / 情景<textarea v-model="taskScenario" maxlength="200" placeholder="如：山区失踪人员搜救，搜索范围 3 公里" rows="2"></textarea></label>
          <label class="span2">任务详情 / 约束<textarea v-model="taskConstraints" maxlength="100" placeholder="如：注意落石，不要单独进入崖壁" rows="2"></textarea></label>
          <label class="span2">关联任务区域
            <select v-model="missionAreaFenceId">
              <option :value="null">未关联（可在地图上圈划）</option>
              <option v-for="f in geofences" :key="f.id" :value="f.id">{{ f.name }}{{ f.shapeType === 'POLYGON' ? '（多边形）' : `（${f.radiusMeters}m）` }}</option>
            </select>
            <button type="button" @click="viewingAreaFenceId = missionAreaFenceId; view = 'screen'">到三维地图设置 / 查看范围</button>
          </label>
          <label class="span2">搜索目的地（输入时下方弹出候选可点选，输完点「搜索」自动填入经纬度）
            <div class="search-row">
              <input v-model="placeKeyword" :disabled="geocoding" placeholder="如：瑞安市人民医院" @input="onPlaceInput" @keydown.enter.prevent="searchPlaces(true)">
              <button type="button" :disabled="geocoding" @click="searchPlaces(true)">{{ geocoding ? '搜索中…' : '搜索' }}</button>
            </div>
          </label>
          <div v-if="placeResults.length" class="place-results span2">
            <button v-for="(p, i) in placeResults" :key="i" type="button" class="place-chip" @click="pickPlace(p)">
              <b>{{ p.name }}</b><small>{{ p.address }}</small>
            </button>
          </div>
          <label class="span2">目的地名称<input v-model="destName" placeholder="目的地名称，如：下街村集中点"></label>
          <label class="span2">地址（可选）<input v-model="destAddress" placeholder="地址描述（可选）"></label>
          <label>纬度(GCJ-02)<input v-model="destLat" inputmode="decimal" placeholder="如 28.0012"></label>
          <label>经度(GCJ-02)<input v-model="destLng" inputmode="decimal" placeholder="如 120.6789"></label>
          <div class="span2 mission-actions" style="margin-top:6px;">
            <button type="submit" class="btn-primary" :disabled="navSending">
              {{ navSending ? '下发中…' : '发送救援地点' }}
            </button>
            <button type="button" :disabled="navSending" @click="clearDispatch">清空</button>
            <small>{{ navMessage }}</small>
          </div>
        </form>
        <p v-if="navError" class="err" role="alert">{{ navError }}</p>
        <div v-if="navReceipt" class="nav-hint" role="status">
          <strong>{{ navReceipt.command === 'NAV_CANCEL' ? '取消目的地' : '目的地下发' }}：{{ receiptLabel(navReceipt.deliveryStatus) }}</strong>
          <span>请求编号：{{ navReceipt.requestId || '旧记录无编号' }} · {{ navReceipt.name }}</span>
          <span v-if="navReceipt.error">{{ navReceipt.error }}</span>
          <div class="mission-actions">
            <button v-if="navReceipt.requestId && ['FAILED','TIMEOUT','QUEUED','PENDING'].includes(navReceipt.deliveryStatus)" type="button" :disabled="navSending" @click="updateNavigation('retry')">重试当前请求</button>
            <button v-if="navReceipt.requestId && navReceipt.status === 'ACTIVE'" type="button" :disabled="navSending" @click="updateNavigation('cancel')">取消目的地</button>
            <button type="button" @click="loadReceipt">刷新回执</button>
          </div>
        </div>
        <div class="nav-hint">
          <span>经纬度为 GCJ-02（高德坐标系）。</span>
          <span>若无高德 Key，可手动填写经纬度；有 Key 时可在地图上选点后自动填充。</span>
          <span>记录生成仅说明后台已保存；设备是否收到目标须另外核验。识别情景为全局配置，不支持各摄像头独立任务。</span>
        </div>
      </article>
      <article class="panel mission-status">
        <div class="panel-head"><h3>当前任务</h3><span class="mission-live-dot" :class="{ live: !!missionContext.updatedAt }">{{ missionContext.updatedAt ? '已发布' : '待创建' }}</span></div>
        <div v-if="missionContext.updatedAt" class="mission-card">
          <p><b>类型：</b>{{ missionContext.missionType || '未设' }}</p>
          <p><b>名称：</b>{{ missionContext.scenario || '未设' }}</p>
          <p><b>详情：</b>{{ missionContext.constraints || '无' }}</p>
          <p><b>识别目标：</b>{{ missionTargetsLabel }}</p>
          <p><b>任务区域：</b>{{ missionContext.areaFenceId ? `围栏 #${missionContext.areaFenceId}` : '未关联' }}</p>
          <p><b>更新：</b>{{ formatTime(missionContext.updatedAt) }}</p>
          <div class="mission-status-grid"><div><small>识别目标</small><strong>{{ targetCount }} 项</strong></div><div><small>区域绑定</small><strong>{{ missionContext.areaFenceId ? '已关联' : '未关联' }}</strong></div><div><small>指挥上下文</small><strong>已同步</strong></div></div>
        </div>
        <div v-else class="mission-empty">
          <div class="mission-empty-head"><div class="mission-empty-mark">＋</div><div><strong>尚未建立任务</strong><p>填写左侧任务信息并下发救援地点后，当前行动信息会在这里集中显示。</p></div></div>
          <div class="mission-next-steps" aria-label="任务创建流程">
            <div><span>01</span><b>选择任务类型</b><small>{{ taskType || '待选择' }}</small></div>
            <div><span>02</span><b>填写任务情景</b><small>{{ taskScenario ? '已填写' : '待填写' }}</small></div>
            <div><span>03</span><b>下发救援地点</b><small>自动生成搜救任务</small></div>
          </div>
          <div class="mission-empty-status"><span class="status-dot"></span><span>当前状态</span><b>等待任务信息</b></div>
        </div>
        <div class="mission-status-note"><span>保存后会同步到设备、事件和 AI 分析。</span><span>不改变既有设备控制流程</span></div>
      </article>

      <section class="panel task-records" aria-labelledby="task-records-title">
        <header class="task-records-head">
          <div><small>RESCUE TASK LOG</small><h3 id="task-records-title">搜救任务记录</h3><p>任务下发后自动生成；在这里查看执行中的任务并完成结案。</p></div>
          <span class="task-records-count">{{ rescueTasks.length }} 条记录</span>
        </header>
        <div v-if="!rescueTasks.length" class="task-records-empty">
          <div class="task-records-empty-mark">⌁</div>
          <div><b>还没有已下发的搜救任务</b><p>完成上方任务简报、目的地和设备选择后，点击“发送救援地点”，记录会自动出现在这里。</p></div>
        </div>
        <div v-else class="task-record-list">
          <article v-for="task in rescueTasks" :key="task.id" class="task-record" :class="{ 'is-finished': task.status === 'FINISHED' }">
            <div class="task-record-main">
              <div class="task-record-title"><b>{{ task.locationName || '未命名地点' }}</b><span :class="task.status === 'FINISHED' ? 'is-finished' : 'is-active'">{{ task.status === 'FINISHED' ? '已结束' : '进行中' }}</span></div>
              <p>{{ briefText(task.scenario) }}</p>
              <div class="task-record-meta"><span>设备 · {{ rescueDeviceLabel(task.deviceId) }}</span><span>开始 · {{ formatTime(task.startTime) }}</span><span v-if="task.endTime">结束 · {{ formatTime(task.endTime) }}</span></div>
              <div class="task-record-brief"><span>类型：{{ briefText(task.missionType) }}</span><span v-if="task.constraints">约束：{{ task.constraints }}</span><span v-if="detectLabels(task.detectTargets)">识别：{{ detectLabels(task.detectTargets) }}</span></div>
            </div>
            <div class="task-record-actions"><button v-if="task.areaFenceId" type="button" class="task-record-map" @click="showTaskRegion(task)">查看区域</button><button v-if="task.status === 'IN_PROGRESS'" type="button" class="task-record-finish" @click="finishTask(task)">搜救结束</button><button type="button" class="task-record-delete" @click="askDeleteTask(task)">删除记录</button></div>
          </article>
        </div>
      </section>
      <p v-if="mapRegionMessage" class="region-message" role="status">{{ mapRegionMessage }}</p>
    </section>

    <div v-if="pendingDelete" class="task-record-mask" @click.self="cancelDeleteTask">
      <div class="task-record-modal"><h3>确认删除任务记录？</h3><p>删除后无法恢复，仅删除记录，不会撤销已经下发到设备的导航。</p><div class="task-record-modal-target"><b>{{ pendingDelete.locationName || '未命名地点' }}</b><small>{{ formatTime(pendingDelete.startTime) }}</small></div><div class="task-record-modal-actions"><button type="button" @click="cancelDeleteTask">取消</button><button type="button" @click="confirmDeleteTask">确认删除</button></div></div>
    </div>
  </div>
</template>

<style scoped>
.task-record-map{background:var(--ui-blue-soft);color:var(--ui-blue)}.region-message{grid-column:1/-1;margin:0;color:var(--ui-muted);font-size:13px}
.ai-task-actions{display:flex;gap:5px;align-items:center;margin-left:auto;margin-right:5px}.ai-task-actions :deep(.ai-action-button){white-space:nowrap}
.mission-type-hint{display:block;color:var(--ui-blue);font-size:12px;margin-top:2px}
.mission-type-grid{display:grid;grid-template-columns:repeat(4,minmax(0,1fr));gap:8px;margin-top:7px}
.mission-type-grid button{min-height:58px;text-align:left;padding:9px 10px;border:1px solid var(--ui-line);border-radius:10px;background:var(--ui-soft);color:var(--ui-text);cursor:pointer;transition:.18s ease}
.mission-type-grid button:hover{border-color:#aec3f8;background:#f1f5ff}.mission-type-grid button.active{border-color:#7da2f7;background:var(--ui-blue-soft);box-shadow:inset 0 0 0 1px #7da2f7}
.mission-type-grid b{display:block;font-size:13px}.mission-type-grid small{display:block;margin-top:4px;color:var(--ui-muted);font-size:11px;line-height:1.35}
.mission-live-dot{display:inline-flex;align-items:center;gap:6px;font-size:12px;color:#8b9dad}
.mission-live-dot::before{content:"";width:8px;height:8px;border-radius:50%;background:#b6c2d2;flex:0 0 auto}
.mission-live-dot.live{color:var(--ui-ok)}
.mission-live-dot.live::before{background:var(--ui-ok);animation:livePulse 1.8s ease-in-out infinite}
@keyframes livePulse{0%,100%{box-shadow:0 0 0 3px rgba(67,185,143,.22)}50%{box-shadow:0 0 0 7px rgba(67,185,143,0)}}
@media (prefers-reduced-motion:reduce){.mission-live-dot.live::before{animation:none}}.mission-card{display:flex;flex-direction:column;gap:1px}.mission-status-grid{display:grid;grid-template-columns:repeat(3,1fr);gap:8px;margin-top:12px}.mission-status-grid div{padding:10px;border:1px solid var(--ui-line);border-radius:10px;background:var(--ui-soft)}.mission-status-grid small{display:block;color:var(--ui-muted);font-size:11px}.mission-status-grid strong{display:block;color:var(--ui-text);font-size:13px;margin-top:4px}.mission-empty{padding:28px 8px 22px}.mission-empty-head{display:flex;align-items:center;gap:13px;width:100%;text-align:left}.mission-empty-mark{display:grid;place-items:center;flex:0 0 54px;width:54px;height:54px;border-radius:18px;background:var(--ui-blue-soft);color:var(--ui-blue);font-size:30px}.mission-empty strong{font-size:18px;color:var(--ui-text)}.mission-empty p{color:var(--ui-muted);font-size:13px;line-height:1.6;margin:6px 0 0}.mission-next-steps{display:grid;grid-template-columns:repeat(3,1fr);gap:8px;width:100%;margin-top:22px}.mission-next-steps>div{min-height:82px;padding:10px;border:1px solid var(--ui-line);border-radius:11px;background:var(--ui-soft)}.mission-next-steps span{display:block;color:var(--ui-blue);font-size:11px;font-weight:700;letter-spacing:.08em}.mission-next-steps b{display:block;margin-top:8px;color:var(--ui-text);font-size:12px}.mission-next-steps small{display:block;margin-top:4px;color:var(--ui-muted);font-size:11px;line-height:1.35}.mission-empty-status{display:flex;align-items:center;gap:7px;width:100%;margin-top:14px;padding:10px 12px;border-radius:10px;background:#fbfdff;color:var(--ui-muted);font-size:11px}.mission-empty-status b{margin-left:auto;color:#8b9dad;font-weight:600}.status-dot{width:8px;height:8px;border-radius:50%;background:#f2bd61;box-shadow:0 0 0 4px #fff4dc}.mission-status-note{display:flex;justify-content:space-between;gap:12px;flex-wrap:wrap;margin-top:12px;color:var(--ui-muted);font-size:11px}
.target-check{display:flex;flex-wrap:wrap;gap:8px 14px;margin-top:4px}.target-opt{display:inline-flex;align-items:center;gap:5px;font-size:13px;color:var(--ui-text);cursor:pointer}.target-opt input{accent-color:var(--ui-blue)}.hint{display:block;width:100%;color:var(--ui-muted);font-size:11px;margin-top:2px}
@media(max-width:860px){.mission-type-grid{grid-template-columns:repeat(2,minmax(0,1fr))}.mission-status-grid{grid-template-columns:1fr}.mission-next-steps{grid-template-columns:1fr}}
.nav-panel .panel-head small{color:var(--ui-muted)}
.nav-hint{display:flex;flex-direction:column;gap:4px;margin-top:12px;padding:10px 12px;background:var(--ui-soft);border:1px solid var(--ui-line);border-radius:10px}
.nav-hint span{font-size:11px;color:var(--ui-muted);line-height:1.5}
.err{color:var(--ui-danger);font-size:13px;margin:8px 0 0}
.search-row{display:flex;gap:8px}
.search-row input{flex:1;min-width:0}
.search-row button{white-space:nowrap}
.place-results{display:flex;flex-direction:column;gap:6px}
.place-chip{display:flex;flex-direction:column;align-items:flex-start;padding:8px 10px;border:1px solid var(--ui-line);border-radius:8px;background:var(--ui-soft);cursor:pointer;text-align:left;transition:.15s}
.place-chip:hover{border-color:var(--ui-blue);background:var(--ui-blue-soft)}
.place-chip b{font-size:13px;color:var(--ui-text)}
.place-chip small{font-size:11px;color:var(--ui-muted)}
.task-records{grid-column:1/-1;padding:0;overflow:hidden}
.task-records-head{display:flex;justify-content:space-between;align-items:flex-start;gap:18px;padding:18px 20px 15px;border-bottom:1px solid var(--ui-line)}
.task-records-head small{color:#7790b6;font:600 9px/1.2 ui-monospace,"Cascadia Mono",monospace;letter-spacing:.13em}.task-records-head h3{margin:6px 0 3px;color:var(--ui-text);font-size:17px}.task-records-head p{margin:0;color:var(--ui-muted);font-size:11px}.task-records-count{padding:5px 9px;border-radius:999px;background:var(--ui-blue-soft);color:var(--ui-blue);font-size:11px;white-space:nowrap}
.task-records-empty{display:flex;align-items:center;gap:13px;margin:16px 20px;padding:16px;border:1px dashed #d7e2ef;border-radius:12px;background:#fbfdff}.task-records-empty-mark{display:grid;place-items:center;width:38px;height:38px;border-radius:12px;background:var(--ui-blue-soft);color:var(--ui-blue);font-size:23px}.task-records-empty b{color:var(--ui-text);font-size:13px}.task-records-empty p{margin:4px 0 0;color:var(--ui-muted);font-size:11px;line-height:1.5}
.task-record-list{display:grid;gap:10px;padding:16px 20px 20px}.task-record{display:flex;justify-content:space-between;gap:18px;padding:14px;border:1px solid var(--ui-line);border-left:3px solid var(--ui-blue);border-radius:12px;background:#fbfdff}.task-record.is-finished{border-left-color:#b8c4d3;background:#fcfdff}.task-record-main{min-width:0}.task-record-title{display:flex;align-items:center;gap:8px}.task-record-title>b{color:var(--ui-text);font-size:14px}.task-record-title span{padding:2px 8px;border-radius:999px;font-size:10px}.task-record-title span.is-active{background:var(--ui-blue-soft);color:var(--ui-blue)}.task-record-title span.is-finished{background:#eaf8f3;color:#298366}.task-record-main>p{margin:6px 0;color:#3f526e;font-size:12px}.task-record-meta{display:flex;flex-wrap:wrap;gap:6px 15px;color:var(--ui-muted);font-size:11px}.task-record-brief{display:flex;flex-wrap:wrap;gap:5px 12px;margin-top:8px;color:#70819a;font-size:11px}.task-record-actions{display:flex;align-items:center;gap:7px;flex:none}.task-record-actions button{border:0;border-radius:9px;padding:8px 11px;cursor:pointer;font-size:11px;font-weight:600}.task-record-finish{background:var(--ui-blue);color:#fff}.task-record-delete{background:#fff0f2;color:#c64b5e}.task-record-mask{position:fixed;inset:0;z-index:200;display:grid;place-items:center;background:rgba(20,30,45,.45);backdrop-filter:blur(2px)}.task-record-modal{width:min(390px,92vw);padding:20px 22px;border:1px solid var(--ui-line);border-radius:16px;background:#fff;box-shadow:0 18px 40px rgba(42,62,97,.18)}.task-record-modal h3{margin:0 0 8px;color:var(--ui-text);font-size:16px}.task-record-modal p{margin:0;color:#5e6e86;font-size:12px;line-height:1.6}.task-record-modal-target{display:grid;gap:3px;margin-top:12px;padding:9px 11px;border-radius:10px;background:var(--ui-soft)}.task-record-modal-target b{color:var(--ui-text);font-size:13px}.task-record-modal-target small{color:var(--ui-muted);font-size:11px}.task-record-modal-actions{display:flex;justify-content:flex-end;gap:8px;margin-top:16px}.task-record-modal-actions button{border:0;border-radius:9px;padding:8px 13px;cursor:pointer;font-size:12px}.task-record-modal-actions button:first-child{background:var(--ui-soft);color:#5f6f86}.task-record-modal-actions button:last-child{background:#e26779;color:#fff}
@media(max-width:680px){.task-records-head{display:grid;gap:10px;padding:16px}.task-records-count{width:max-content}.task-records-empty{align-items:flex-start;margin:14px 16px;padding:14px}.task-record-list{padding:14px 16px 16px}.task-record{display:grid;gap:12px}.task-record-actions{justify-content:flex-start}.task-record-actions button{flex:1}.task-record-meta,.task-record-brief{display:grid;gap:4px}}
</style>
