<script setup>
import { computed, onMounted, ref } from 'vue'
import { useRescue } from '../composables/useRescue.js'
import { getSessionToken } from '../composables/useAuth.js'
import { demoAccounts } from '../composables/demoData.js'

const { apiBase, deviceRowsWithType, refresh, demoMode } = useRescue()
const wearableBindings = ref([])
const cameraBindings = ref([])
const accounts = ref([])
const rows = ref([])
const message = ref('正在读取现场人员与设备关系…')
const busyKey = ref('')

const headers = (extra = {}) => ({ Authorization: `Bearer ${getSessionToken()}`, ...extra })
const knownHelmets = computed(() => unique(['helmet_01', ...deviceRowsWithType.value.filter(item => item.type === 'HELMET' && !String(item.deviceId).startsWith('camera')).map(item => item.deviceId), ...rows.value.map(row => row.helmetId)]))
const knownWristbands = computed(() => unique([...deviceRowsWithType.value.filter(item => item.type === 'VEST').map(item => item.deviceId), ...rows.value.map(row => row.wristbandId)]))
const knownCameras = computed(() => unique(['camera_01', ...cameraBindings.value.map(item => item.cameraId), ...rows.value.map(row => row.cameraId)]))
const normalizedAccounts = computed(() => accounts.value.map(item => typeof item === 'string' ? { username: item, label: item } : { username: item.username, label: item.displayName ? `${item.displayName} · ${item.username}` : item.username }).filter(item => item.username))

function unique(values) { return [...new Set(values.filter(Boolean).map(value => String(value).trim()).filter(Boolean))] }
function makeRow(values = {}) {
  return { key: values.key || `draft-${Date.now()}-${Math.random()}`, persistedWearable: false, persistedCamera: false, wearerAccount: '', helmetId: '', cameraId: '', wristbandId: '', ...values }
}
function usedByAnother(field, value, row) {
  const actual = String(value || '').trim()
  return actual && rows.value.some(item => item.key !== row.key && String(item[field] || '').trim() === actual)
}
function duplicateMessage(row) {
  if (usedByAnother('wearerAccount', row.wearerAccount, row)) return '同一账号不能同时分配给两名现场人员'
  if (usedByAnother('helmetId', row.helmetId, row)) return '同一顶头盔不能同时出现在两个人员编组中'
  if (usedByAnother('cameraId', row.cameraId, row)) return '同一台独立摄像头不能重复安装'
  if (usedByAnother('wristbandId', row.wristbandId, row)) return '同一只手环不能同时分配给两名现场人员'
  return ''
}
function mergeRows() {
  const byHelmet = new Map()
  wearableBindings.value.forEach(binding => byHelmet.set(binding.helmetId, makeRow({
    key: `helmet-${binding.helmetId}`,
    persistedWearable: true,
    sourceWearableHelmetId: binding.helmetId,
    wearerAccount: binding.wearerAccount || '',
    helmetId: binding.helmetId || '',
    wristbandId: binding.wristbandId || '',
  })))
  cameraBindings.value.forEach(binding => {
    if (!binding.helmetId) return
    const row = byHelmet.get(binding.helmetId) || makeRow({ key: `helmet-${binding.helmetId}`, helmetId: binding.helmetId })
    row.cameraId = binding.cameraId || ''
    row.persistedCamera = true
    row.sourceCameraId = binding.cameraId || ''
    byHelmet.set(binding.helmetId, row)
  })
  const boundCameraIds = new Set(cameraBindings.value.filter(item => item.helmetId).map(item => item.cameraId))
  cameraBindings.value.filter(item => item.cameraId && !boundCameraIds.has(item.cameraId)).forEach(binding => byHelmet.set(`camera-${binding.cameraId}`, makeRow({ key: `camera-${binding.cameraId}`, cameraId: binding.cameraId, sourceCameraId: binding.cameraId })))
  rows.value = [...byHelmet.values()]
  message.value = rows.value.length ? `已读取 ${rows.value.length} 组人员装备编组，请补齐或调整后保存` : '尚未建立人员装备编组'
}
async function load() {
  if (demoMode) {
    wearableBindings.value = [
      { helmetId: 'helmet_01', wearerAccount: '现场一组', wristbandId: 'vest_01' },
      { helmetId: 'helmet_02', wearerAccount: '林区巡查员', wristbandId: 'vest_02' },
    ]
    cameraBindings.value = [
      { cameraId: 'camera_01', helmetId: 'helmet_01' },
      { cameraId: 'camera_02', helmetId: 'helmet_02' },
    ]
    accounts.value = demoAccounts.map(item => ({ ...item }))
    mergeRows()
    message.value = '演示数据：已读取 2 组人员装备编组，可用于截图展示'
    return
  }
  try {
    const [wearableResponse, cameraResponse, accountResponse] = await Promise.all([
      fetch(`${apiBase}/wearable-bindings`, { headers: headers() }),
      fetch(`${apiBase}/cameras`, { headers: headers() }),
      fetch(`${apiBase}/auth/accounts`, { headers: headers() }),
    ])
    if (!wearableResponse.ok || !cameraResponse.ok) throw new Error('服务响应异常')
    wearableBindings.value = await wearableResponse.json()
    cameraBindings.value = await cameraResponse.json()
    accounts.value = accountResponse.ok ? await accountResponse.json() : []
    mergeRows()
  } catch {
    message.value = '无法读取编组数据，请确认后台服务已启动且已登录管理员账号'
  }
}
function addPerson() { rows.value = [...rows.value, makeRow()] }
function removeDraft(row) { rows.value = rows.value.filter(item => item.key !== row.key) }
async function save(row) {
  if (demoMode) { message.value = '演示模式下仅用于查看，未连接真实后台'; return }
  row.wearerAccount = row.wearerAccount.trim(); row.helmetId = row.helmetId.trim(); row.cameraId = row.cameraId.trim(); row.wristbandId = row.wristbandId.trim()
  if (!row.wearerAccount || !row.helmetId || !row.cameraId || !row.wristbandId) { message.value = '请为该人员补齐账号、主头盔、独立摄像头和手环'; return }
  const duplicate = duplicateMessage(row)
  if (duplicate) { message.value = duplicate; return }
  busyKey.value = row.key
  try {
    const wearableResponse = await fetch(`${apiBase}/wearable-bindings/${encodeURIComponent(row.helmetId)}`, {
      method: 'PUT', headers: headers({ 'content-type': 'application/json' }),
      body: JSON.stringify({ wearerAccount: row.wearerAccount, wristbandId: row.wristbandId }),
    })
    const wearableBody = await wearableResponse.json().catch(() => ({}))
    if (!wearableResponse.ok) throw new Error(wearableBody.message || '保存头盔与手环关系失败')
    const cameraResponse = await fetch(`${apiBase}/cameras/${encodeURIComponent(row.cameraId)}/binding`, {
      method: 'PUT', headers: headers({ 'content-type': 'application/json' }), body: JSON.stringify({ helmetId: row.helmetId }),
    })
    const cameraBody = await cameraResponse.json().catch(() => ({}))
    if (!cameraResponse.ok) throw new Error(cameraBody.message || '保存摄像头安装关系失败')
    const cleanup = []
    if (row.sourceWearableHelmetId && row.sourceWearableHelmetId !== row.helmetId) cleanup.push(fetch(`${apiBase}/wearable-bindings/${encodeURIComponent(row.sourceWearableHelmetId)}`, { method: 'DELETE', headers: headers() }))
    if (row.sourceCameraId && row.sourceCameraId !== row.cameraId) cleanup.push(fetch(`${apiBase}/cameras/${encodeURIComponent(row.sourceCameraId)}/binding`, { method: 'DELETE', headers: headers() }))
    const cleanupResponses = await Promise.all(cleanup)
    if (cleanupResponses.some(response => !response.ok)) throw new Error('新编组已保存，但旧设备关系未能完全解除')
    await load(); await refresh()
    message.value = `${row.wearerAccount} 的主副设备编组已保存`
  } catch (error) {
    message.value = `${error.message || '保存失败'}；如已提示头盔/手环保存成功，请补齐摄像头后再次保存。`
  } finally { busyKey.value = '' }
}
async function unbind(row) {
  if (!row.persistedWearable && !row.persistedCamera) { removeDraft(row); return }
  if (demoMode) { message.value = '演示模式下仅用于查看，未修改真实设备关系'; return }
  if (!window.confirm(`确定解除“${row.wearerAccount || row.helmetId || row.cameraId}”的装备编组吗？设备会保留在台账中。`)) return
  busyKey.value = row.key
  try {
    const operations = []
    if (row.persistedWearable && row.helmetId) operations.push(fetch(`${apiBase}/wearable-bindings/${encodeURIComponent(row.helmetId)}`, { method: 'DELETE', headers: headers() }))
    if (row.persistedCamera && row.cameraId) operations.push(fetch(`${apiBase}/cameras/${encodeURIComponent(row.cameraId)}/binding`, { method: 'DELETE', headers: headers() }))
    const responses = await Promise.all(operations)
    if (responses.some(response => !response.ok)) throw new Error('部分关系解除失败')
    await load(); await refresh(); message.value = '该人员的设备关系已解除，设备仍保留在台账中'
  } catch (error) { message.value = error.message || '解除编组失败' } finally { busyKey.value = '' }
}
onMounted(load)
</script>

<template>
  <article class="equipment-binding panel">
    <header class="equipment-binding__head">
      <div><span>FIELD EQUIPMENT ROSTER</span><h3>现场人员装备编组</h3><p>每行对应一名已注册现场人员：头盔是主设备，独立摄像头与手环是并列副设备。两种绑定地位相同，均归属该头盔。</p></div>
      <button type="button" @click="addPerson">＋ 添加人员</button>
    </header>
    <p class="equipment-binding__message" role="status">{{ message }}</p>
    <div v-if="rows.length" class="equipment-binding__table-wrap">
      <table class="equipment-binding__table">
        <colgroup><col class="col-person"><col class="col-helmet"><col class="col-camera"><col class="col-wristband"><col class="col-actions"></colgroup>
        <thead><tr><th>现场人员</th><th>主设备</th><th colspan="2">并列副设备</th><th><span class="sr-only">操作</span></th></tr><tr class="subhead"><th>已注册账号</th><th>头盔</th><th>独立摄像头</th><th>手环</th><th>保存关系</th></tr></thead>
        <tbody>
          <tr v-for="(row, index) in rows" :key="row.key">
            <td><label class="sr-only" :for="`person-${row.key}`">人员 {{ index + 1 }} 的注册账号</label><select :id="`person-${row.key}`" v-model="row.wearerAccount"><option value="">选择已注册账号</option><option v-for="account in normalizedAccounts" :key="account.username" :value="account.username" :disabled="usedByAnother('wearerAccount', account.username, row)">{{ account.label }}</option></select></td>
            <td><label class="sr-only" :for="`helmet-${row.key}`">人员 {{ index + 1 }} 的主头盔</label><input :id="`helmet-${row.key}`" v-model="row.helmetId" list="equipment-helmets" placeholder="如 helmet_01" maxlength="64" autocomplete="off"></td>
            <td><label class="sr-only" :for="`camera-${row.key}`">人员 {{ index + 1 }} 的独立摄像头</label><input :id="`camera-${row.key}`" v-model="row.cameraId" list="equipment-cameras" placeholder="如 camera_01" maxlength="64" autocomplete="off"></td>
            <td><label class="sr-only" :for="`wristband-${row.key}`">人员 {{ index + 1 }} 的手环</label><input :id="`wristband-${row.key}`" v-model="row.wristbandId" list="equipment-wristbands" placeholder="如 wristband_01" maxlength="64" autocomplete="off"></td>
            <td class="equipment-binding__actions"><button class="save" type="button" :disabled="!!busyKey" @click="save(row)">{{ busyKey === row.key ? '保存中…' : '保存' }}</button><button type="button" :disabled="!!busyKey" @click="unbind(row)">{{ row.persistedWearable || row.persistedCamera ? '解除' : '移除' }}</button></td>
          </tr>
        </tbody>
      </table>
    </div>
    <div v-else class="equipment-binding__empty"><b>还没有人员装备编组</b><span>点击右上角“添加人员”，每次新增一位现场队员及其完整主副设备关系。</span></div>
    <datalist id="equipment-helmets"><option v-for="item in knownHelmets" :key="item" :value="item" /></datalist>
    <datalist id="equipment-cameras"><option v-for="item in knownCameras" :key="item" :value="item" /></datalist>
    <datalist id="equipment-wristbands"><option v-for="item in knownWristbands" :key="item" :value="item" /></datalist>
    <footer class="equipment-binding__rule"><b>编组规则</b><span>一个账号、一顶头盔、一台摄像头、一只手环在同一时刻只属于一名人员；摄像头和手环均以同一顶头盔为归属，不存在“摄像头绑定手环”。</span></footer>
  </article>
</template>

<style scoped>
.equipment-binding{margin:18px;padding:20px;border-left:1px solid var(--ui-line)}.equipment-binding__head{display:flex;align-items:flex-start;justify-content:space-between;gap:18px;padding-bottom:15px;border-bottom:1px solid #e5eef6}.equipment-binding__head span{display:block;color:#7290b0;font-size:10px;font-weight:800;letter-spacing:.13em}.equipment-binding__head h3{margin:5px 0;color:#203a56;font-size:18px}.equipment-binding__head p{max-width:760px;margin:0;color:#617b95;font-size:12px;line-height:1.6}.equipment-binding__head button{flex:none;padding:9px 13px;border:1px solid #b8cff1;border-radius:9px;background:#edf4ff;color:#326bd1;font:700 12px inherit;cursor:pointer}.equipment-binding__message{margin:11px 0;color:#71879d;font-size:11px}.equipment-binding__table-wrap{overflow-x:auto;border:1px solid #dce7f0;border-radius:12px}.equipment-binding__table{width:100%;min-width:900px;table-layout:fixed;border-collapse:collapse;background:#fbfdff}.col-person{width:24%}.col-helmet{width:21%}.col-camera{width:21%}.col-wristband{width:20%}.col-actions{width:14%}.equipment-binding__table th{padding:10px 11px;border-bottom:1px solid #e0eaf3;background:#f3f8fd;color:#476887;font-size:11px;text-align:left}.equipment-binding__table .subhead th{padding-top:0;background:#f3f8fd;color:#7a93aa;font-size:10px;font-weight:700}.equipment-binding__table td{padding:10px 11px;border-bottom:1px solid #e8eff5}.equipment-binding__table tr:last-child td{border-bottom:0}.equipment-binding__table input,.equipment-binding__table select{width:100%;min-width:0;box-sizing:border-box;padding:9px 10px;border:1px solid #d3e0ec;border-radius:8px;background:#fff;color:#283e59;font:500 12px inherit}.equipment-binding__table input:focus,.equipment-binding__table select:focus{outline:3px solid rgba(61,119,232,.14);border-color:#4b80e8}.equipment-binding__actions{display:flex;gap:6px;white-space:nowrap}.equipment-binding__actions button{min-height:35px;min-width:0;padding:0 8px;border:1px solid #d5e1ed;border-radius:8px;background:#fff;color:#5d738b;font-size:11px;cursor:pointer}.equipment-binding__actions .save{border-color:#3d77e8;background:#3d77e8;color:#fff}.equipment-binding__actions button:disabled{opacity:.55;cursor:not-allowed}.equipment-binding__empty{display:grid;gap:4px;padding:17px;border:1px dashed #d2e0ed;border-radius:10px;color:#71869b;font-size:11px}.equipment-binding__empty b{color:#3d5873}.equipment-binding__rule{display:flex;align-items:flex-start;gap:10px;margin-top:11px;padding:9px 11px;border-radius:9px;background:#f4f8fc;color:#71879d;font-size:11px;line-height:1.55}.equipment-binding__rule b{flex:none;color:#496987}.sr-only{position:absolute;width:1px;height:1px;padding:0;margin:-1px;overflow:hidden;clip:rect(0,0,0,0);white-space:nowrap;border:0}@media(max-width:700px){.equipment-binding{margin:14px;padding:15px}.equipment-binding__head{display:block}.equipment-binding__head button{margin-top:12px}.equipment-binding__rule{display:grid;gap:3px}}
</style>
