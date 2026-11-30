<script setup>
import { computed, onBeforeUnmount, onMounted, ref } from 'vue'
import { useRescue } from '../composables/useRescue.js'
import { analyticsIcon, cameraIcon, devicesIcon, geofenceIcon, mapIcon, onlineIcon, oxygenIcon, personnelIcon, temperatureIcon } from '../assets/icons/rescue/index.js'
const {
  deviceRows, lastRefreshedAt, formatTimeShort, selfCheckByDevice,
  moduleCatalog, catalogFor, addModule, removeModule, deviceTypeFromId,
} = useRescue()

const typeFilter = ref('ALL')
const filteredDevices = computed(() => {
  if (typeFilter.value === 'ALL') return deviceRows.value
  return deviceRows.value.filter(d => deviceTypeFromId(d.deviceId) === typeFilter.value)
})

// 当前类型对应的清单（响应式，增删会实时反映）
const catalogList = computed(() => {
  if (typeFilter.value === 'ALL') {
    // 全部视图复用 allCatalog，避免 GPS / 警示灯同时属于两类设备时
    // 型号字段被第一条 API 记录覆盖。
    return allCatalog.value
  }
  return catalogFor(typeFilter.value)
})

const allCatalog = computed(() => {
  const map = new Map()
  Object.entries(moduleCatalog.value || {}).forEach(([type, list]) => {
    for (const item of Array.isArray(list) ? list : []) {
      if (!map.has(item.key)) map.set(item.key, { ...item, types: [type] })
      else if (!map.get(item.key).types.includes(type)) {
        const current = map.get(item.key)
        current.types.push(type)
        if (item.model && item.model !== current.model) current.model = `${current.model || '待确认'}；${item.model}`
      }
    }
  })
  return Array.from(map.values())
})
const helmetCount = computed(() => allCatalog.value.filter(item => item.types.includes('HELMET')).length)
const vestCount = computed(() => allCatalog.value.filter(item => item.types.includes('VEST')).length)
const onlineDeviceCount = computed(() => deviceRows.value.filter(device => device.online && !device.stale).length)
const verifiedSystemParts = [
  { label: '主控', model: 'ESP32-S3-N16R8（HW678 V0.0）' },
  { label: '显示 / 触摸', model: '2.8 英寸 ST7789 + XPT2046' },
  { label: '麦克风', model: 'INMP441 I2S 数字麦克风' },
  { label: '音频输出', model: 'MAX98357A I2S 功放 + 扬声器' },
  { label: '求救输入', model: '红色金属 SOS 按键 / 开关' },
]

// 后端将来提供 imageUrl 时优先显示实物图；没有实物图的条目先用对应功能图标，
// 这样表格仍有统一的图片入口，后续替换图片地址不需要修改布局。
const moduleIconMap = {
  controller: devicesIcon,
  gps: mapIcon,
  camera: cameraIcon,
  gyroscope: personnelIcon,
  lightSensor: analyticsIcon,
  warningLight: onlineIcon,
  tempHumiditySensor: temperatureIcon,
  heartRateSpo2Sensor: oxygenIcon,
  batteryModule: onlineIcon,
  geomagneticSensor: geofenceIcon,
}
const previewModule = ref(null)
function moduleImageFor(module) { return module?.imageUrl || moduleIconMap[module?.key] || devicesIcon }
function openPreview(module) { previewModule.value = module }
function closePreview() { previewModule.value = null }
function onPreviewKeydown(event) { if (event.key === 'Escape') closePreview() }
onMounted(() => window.addEventListener('keydown', onPreviewKeydown))
onBeforeUnmount(() => window.removeEventListener('keydown', onPreviewKeydown))

// ---------- 搜索 ----------
const keyword = ref('')
const sortKey = ref('label')
const searchedCatalog = computed(() => {
  const kw = keyword.value.trim().toLowerCase()
  if (!kw) return catalogList.value
  return catalogList.value.filter(m =>
    m.label.toLowerCase().includes(kw) || (m.desc || '').toLowerCase().includes(kw) || m.key.toLowerCase().includes(kw) || (m.model || '').toLowerCase().includes(kw)
  )
})

// ---------- 增删 ----------
const showAddForm = ref(false)
const formType = ref('VEST')
const formLabel = ref('')
const formDesc = ref('')
const formMsg = ref('')
const formErr = ref(false)

function openAddForm() {
  formType.value = typeFilter.value === 'ALL' ? 'VEST' : typeFilter.value
  formLabel.value = ''; formDesc.value = ''; formMsg.value = ''; formErr.value = false
  showAddForm.value = true
}
async function submitAdd() {
  const res = await addModule(formType.value, { label: formLabel.value, desc: formDesc.value })
  formMsg.value = res.msg
  formErr.value = !res.ok
  if (res.ok) {
    formLabel.value = ''; formDesc.value = ''
    setTimeout(() => { showAddForm.value = false; formMsg.value = '' }, 900)
  }
}
async function confirmRemove(type, m) {
  if (!confirm(`确认从「${type === 'VEST' ? '救援手环' : '救援头盔'}」元件清单中删除「${m.label}」？`)) return
  const res = await removeModule(type, m.key)
  formMsg.value = res.msg
  formErr.value = !res.ok
  if (res.ok) setTimeout(() => { formMsg.value = '' }, 1200)
}

// 状态显示与统计（保持与原逻辑一致）
function moduleDisplay(value) {
  if (value == null || value === '') return '未上报'
  const v = String(value).trim().toUpperCase()
  if (v === '未装') return '未安装'
  if (['OK', '正常', '启动', '1', 'TRUE', 'ON'].includes(v)) return '已启动'
  if (['FAIL', '异常', '0', 'FALSE', 'OFF'].includes(v)) return '未启动'
  return '已启动'
}
function checkFor(deviceId) { return selfCheckByDevice.value[deviceId] || null }
function stateClassFor(device, key) {
  const rec = checkFor(device.deviceId) || {}
  const value = rec[key]
  if (value == null || value === '') return 'none'
  if (String(value).trim().toUpperCase() === '未装') return 'na'
  return moduleDisplay(value) === '已启动' ? 'ok' : 'fail'
}
const onlineDevices = computed(() => filteredDevices.value.filter(d => d.online && !d.stale))
function hasModule(device, key) {
  return catalogFor(deviceTypeFromId(device.deviceId)).some(m => m.key === key)
}
const moduleStats = computed(() => {
  return searchedCatalog.value.map(m => {
    let ok = 0, fail = 0, na = 0, none = 0, total = 0
    for (const d of onlineDevices.value) {
      if (!hasModule(d, m.key)) continue
      total++
      const cls = stateClassFor(d, m.key)
      if (cls === 'ok') ok++
      else if (cls === 'fail') fail++
      else if (cls === 'na') na++
      else none++
    }
    return { ...m, ok, fail, na, none, total }
  })
})
const sortedModuleStats = computed(() => [...moduleStats.value].sort((a, b) => {
  if (sortKey.value === 'online') return b.total - a.total || a.label.localeCompare(b.label, 'zh-CN')
  if (sortKey.value === 'attention') return (b.fail + b.none) - (a.fail + a.none) || a.label.localeCompare(b.label, 'zh-CN')
  return a.label.localeCompare(b.label, 'zh-CN')
}))
// 当前类型下某 key 所属类型（用于删除时定位；ALL 时按合并推断）
function typeOfKey(key) {
  if (typeFilter.value !== 'ALL') return typeFilter.value
  if ((moduleCatalog.value?.VEST || []).some(m => m.key === key)) return 'VEST'
  return 'HELMET'
}
function typeLabelsFor(key) {
  const types = []
  if ((moduleCatalog.value?.HELMET || []).some(m => m.key === key)) types.push('救援头盔')
  if ((moduleCatalog.value?.VEST || []).some(m => m.key === key)) types.push('救援手环')
  return types.length ? types : ['未分类']
}
</script>

<template>
  <div class="view">
    <header class="topbar">
      <div>
        <h2>元件清单</h2>
        <small>设备组件资产 · 运行状态 · 维护范围</small>
      </div>
      <small class="refresh-note">上次刷新 {{ formatTimeShort(lastRefreshedAt) }}</small>
    </header>

    <section class="module-kpis">
      <article class="kpi-card kpi-blue"><span class="kpi-label">清单元件</span><strong>{{ allCatalog.length }}</strong><small>当前已登记组件</small></article>
      <article class="kpi-card kpi-indigo"><span class="kpi-label">头盔模块</span><strong>{{ helmetCount }}</strong><small>救援头盔组件</small></article>
      <article class="kpi-card kpi-cyan"><span class="kpi-label">救援手环模块</span><strong>{{ vestCount }}</strong><small>救援手环组件</small></article>
      <article class="kpi-card kpi-green"><span class="kpi-label">在线设备</span><strong>{{ onlineDeviceCount }}</strong><small>正在上报的设备</small></article>
    </section>

    <section class="parts-shell">
      <div class="parts-toolbar">
        <div>
          <h3>组件资产</h3>
          <p>按类型筛选、搜索组件，并查看每个组件的设备覆盖情况。</p>
        </div>
        <div class="parts-tools">
          <label class="search-box">
            <span class="sr-only">搜索元件</span>
            <input v-model="keyword" type="search" placeholder="搜索名称、说明或标识" />
            <button v-if="keyword" type="button" class="clear-btn" @click="keyword = ''" title="清空搜索">×</button>
          </label>
          <label class="sort-box">排序
            <select v-model="sortKey">
              <option value="label">名称</option>
              <option value="online">在线设备</option>
              <option value="attention">待核验优先</option>
            </select>
          </label>
          <button type="button" class="add-btn" @click="openAddForm"><span>＋</span> 新增元件</button>
        </div>
      </div>

      <div class="filter-tabs" role="tablist" aria-label="设备类型筛选">
        <button :class="{ active: typeFilter === 'ALL' }" type="button" role="tab" :aria-selected="typeFilter === 'ALL'" @click="typeFilter = 'ALL'">全部 <b>{{ allCatalog.length }}</b></button>
        <button :class="{ active: typeFilter === 'HELMET' }" type="button" role="tab" :aria-selected="typeFilter === 'HELMET'" @click="typeFilter = 'HELMET'">救援头盔 <b>{{ helmetCount }}</b></button>
        <button :class="{ active: typeFilter === 'VEST' }" type="button" role="tab" :aria-selected="typeFilter === 'VEST'" @click="typeFilter = 'VEST'">救援手环 <b>{{ vestCount }}</b></button>
      </div>

      <!-- 新增元件表单 -->
      <div v-if="showAddForm" class="add-form">
        <div class="af-row">
          <label>类型
            <select v-model="formType">
              <option value="VEST">救援手环</option>
              <option value="HELMET">救援头盔</option>
            </select>
          </label>
          <label>名称
            <input v-model="formLabel" type="text" placeholder="如 扩展传感器" />
          </label>
          <label class="af-desc">功能说明
            <input v-model="formDesc" type="text" placeholder="如 采集自定义信号" />
          </label>
        </div>
        <div class="af-actions">
          <button type="button" class="af-submit" @click="submitAdd">保存</button>
          <button type="button" class="af-cancel" @click="showAddForm = false">取消</button>
          <span v-if="formMsg" :class="['af-msg', formErr ? 'af-msg--err' : 'af-msg--ok']">{{ formMsg }}</span>
        </div>
      </div>

      <div v-if="formMsg && !showAddForm" :class="['bar-msg', formErr ? 'bar-msg--err' : 'bar-msg--ok']">{{ formMsg }}</div>

      <div class="table-hint"><span>图片列为功能示意图</span><span>点击缩略图可查看大图</span></div>
      <div class="parts-table-wrap">
        <table class="parts-table">
          <thead>
            <tr>
              <th class="image-col">图片</th>
              <th>元件</th>
              <th>适用设备</th>
              <th>型号 / 规格</th>
              <th>功能说明</th>
              <th>状态概览</th>
              <th>在线覆盖</th>
              <th class="action-col">操作</th>
            </tr>
          </thead>
          <tbody>
            <tr v-for="s in sortedModuleStats" :key="s.key">
              <td class="image-cell">
                <button type="button" class="module-thumb" :aria-label="`查看${s.label}图片`" @click="openPreview(s)">
                  <img :src="moduleImageFor(s)" :alt="`${s.label}图片`" loading="lazy">
                  <span aria-hidden="true">放大</span>
                </button>
              </td>
              <td>
                <div class="module-name"><span class="module-glyph">M</span><div><b>{{ s.label }}</b><small>{{ s.key }}</small></div></div>
              </td>
              <td><div class="type-tags"><span v-for="label in typeLabelsFor(s.key)" :key="label" class="type-tag">{{ label }}</span></div></td>
              <td class="model-cell"><span :class="['model-value', { pending: !s.model || s.model.includes('待确认') }]">{{ s.model || '待确认' }}</span></td>
              <td class="desc-cell">{{ s.desc || '暂无功能说明' }}</td>
              <td><div class="status-summary"><span class="status-chip status-ok">已启动 {{ s.ok }}</span><span class="status-chip status-fail">未启动 {{ s.fail }}</span><span class="status-chip status-none">未上报 {{ s.none }}</span></div></td>
              <td><strong class="coverage-number">{{ s.total }}</strong><small class="coverage-label">台设备</small></td>
              <td class="action-col"><button type="button" class="row-del" @click="confirmRemove(typeOfKey(s.key), s)">删除</button></td>
            </tr>
            <tr v-if="!sortedModuleStats.length"><td colspan="8" class="empty"><span class="empty-icon">⌕</span><b>没有匹配的元件</b><small>换个关键词或清除筛选后再试。</small></td></tr>
          </tbody>
        </table>
      </div>
      <p class="parts-foot">状态来自最近一次自检或遥测；当设备尚未上报时，表格会保留组件并标记“未上报”。</p>
      <section class="baseline-strip" aria-label="已核验系统件">
        <div class="baseline-head"><div><b>已核验系统件</b><small>主控、显示和音频等基础硬件</small></div><span>硬件基线</span></div>
        <div class="baseline-grid"><article v-for="part in verifiedSystemParts" :key="part.label"><small>{{ part.label }}</small><strong>{{ part.model }}</strong></article></div>
        <p>型号来源于项目硬件基线；标记“待确认”的救援手环模块不作为 PCB 下单依据。</p>
      </section>
    </section>
    <div v-if="previewModule" class="module-preview-backdrop" role="presentation" @click.self="closePreview">
      <section class="module-preview-dialog" role="dialog" aria-modal="true" :aria-label="`${previewModule.label}图片预览`">
        <button type="button" class="module-preview-close" aria-label="关闭图片预览" @click="closePreview">×</button>
        <div class="module-preview-image"><img :src="moduleImageFor(previewModule)" :alt="`${previewModule.label}大图`"></div>
        <div class="module-preview-info"><span>元件图片</span><h3>{{ previewModule.label }}</h3><p>{{ previewModule.model || '型号待确认' }}</p><small>{{ previewModule.desc || '暂无功能说明' }}</small></div>
      </section>
    </div>
  </div>
</template>

<style scoped>
.refresh-note{color:#91a8bd}
.module-kpis{display:grid;grid-template-columns:repeat(4,minmax(0,1fr));gap:12px;padding:14px 14px 0}
.kpi-card{position:relative;overflow:hidden;min-height:92px;padding:15px 17px;border:1px solid #dce7f4;border-radius:14px;background:rgba(255,255,255,.9);box-shadow:0 8px 24px rgba(57,92,132,.07)}
.kpi-card::after{content:"";position:absolute;right:-24px;bottom:-32px;width:92px;height:92px;border-radius:50%;background:currentColor;opacity:.08}
.kpi-label{display:block;color:#6d8298;font-size:12px;font-weight:600}
.kpi-card strong{display:block;margin-top:7px;color:#18344c;font-size:26px;line-height:1;font-variant-numeric:tabular-nums}
.kpi-card small{display:block;margin-top:8px;color:#8da0b2;font-size:11px}
.kpi-blue{color:#3c82f6}.kpi-indigo{color:#6d65e8}.kpi-cyan{color:#149bc2}.kpi-green{color:#28a77d}
.parts-shell{margin:14px;padding:18px;border:1px solid #dce7f4;border-radius:16px;background:rgba(255,255,255,.92);box-shadow:0 10px 28px rgba(57,92,132,.08)}
.parts-toolbar{display:flex;justify-content:space-between;align-items:flex-start;gap:16px;flex-wrap:wrap}
.parts-toolbar h3{margin:0;color:#18344c;font-size:17px;letter-spacing:.01em}
.parts-toolbar p{margin:6px 0 0;color:#899caf;font-size:12px}
.parts-tools{display:flex;align-items:center;justify-content:flex-end;gap:8px;flex-wrap:wrap}
.search-box{position:relative;display:flex;align-items:center}
.search-box input{height:34px;width:220px;padding:0 30px 0 12px;border:1px solid #d5e2ef;border-radius:9px;background:#f7faff;color:#24435d;font-size:12px;outline:none;transition:border-color .2s,box-shadow .2s}
.search-box input:focus{border-color:#77aaf4;box-shadow:0 0 0 3px rgba(78,139,231,.12)}
.search-box input::placeholder{color:#a1b1c0}
.clear-btn{position:absolute;right:6px;border:0;background:transparent;color:#8ba0b2;cursor:pointer;font-size:16px;line-height:1}
.sort-box{display:flex;align-items:center;gap:6px;color:#8195a8;font-size:12px;white-space:nowrap}
.sort-box select{height:34px;padding:0 24px 0 10px;border:1px solid #d5e2ef;border-radius:9px;background:#f7faff;color:#35526b;font-size:12px;outline:none}
.add-btn{height:34px;padding:0 13px;border:0;border-radius:9px;background:#2f7ce5;color:#fff;cursor:pointer;font-size:12px;font-weight:600;box-shadow:0 6px 14px rgba(47,124,229,.2);transition:transform .2s,box-shadow .2s}
.add-btn:hover{transform:translateY(-1px);box-shadow:0 8px 18px rgba(47,124,229,.27)}
.filter-tabs{display:flex;gap:5px;margin:18px 0 12px;padding:4px;width:max-content;border-radius:10px;background:#f2f6fb}
.filter-tabs button{height:30px;padding:0 13px;border:0;border-radius:7px;background:transparent;color:#7a8fa3;cursor:pointer;font-size:12px;transition:background .2s,color .2s}
.filter-tabs button b{margin-left:5px;color:#a8b5c2;font-size:11px;font-variant-numeric:tabular-nums}
.filter-tabs button.active{background:#fff;color:#2f71d2;box-shadow:0 2px 8px rgba(55,96,145,.12)}
.filter-tabs button.active b{color:#2f71d2}
.add-form{margin:0 0 12px;padding:13px;border:1px solid #d8e6f2;border-radius:11px;background:#f6faff}
.af-row{display:flex;gap:10px;flex-wrap:wrap}
.af-row label{display:flex;flex-direction:column;gap:5px;color:#74899c;font-size:11px;font-weight:600}
.af-row input,.af-row select{height:32px;padding:0 9px;border:1px solid #d5e2ef;border-radius:7px;background:#fff;color:#35526b;font-size:12px;outline:none}
.af-row input:focus,.af-row select:focus{border-color:#77aaf4}
.af-desc input{width:220px}
.af-actions{display:flex;align-items:center;gap:8px;margin-top:10px}
.af-submit,.af-cancel{height:30px;padding:0 13px;border-radius:7px;cursor:pointer;font-size:12px}
.af-submit{border:0;background:#2f7ce5;color:#fff}.af-cancel{border:1px solid #d5e2ef;background:#fff;color:#6f8497}
.af-msg{font-size:12px}.af-msg--err{color:#d95b6b}.af-msg--ok{color:#24936e}
.bar-msg{margin:0 0 10px;padding:8px 10px;border-radius:8px;font-size:12px}.bar-msg--err{background:#fff1f2;color:#c84c5c}.bar-msg--ok{background:#edf9f4;color:#238c6b}
.parts-table-wrap{overflow-x:auto;border:1px solid #dce7f4;border-radius:12px;background:#fff}
.parts-table{width:100%;min-width:1040px;border-collapse:separate;border-spacing:0;color:#516b82;font-size:12px}
.parts-table th,.parts-table td{padding:13px 13px;text-align:left;border-bottom:1px solid #edf2f7;vertical-align:middle}
.parts-table th{background:#f7faff;color:#7a90a4;font-size:11px;font-weight:700;letter-spacing:.02em;white-space:nowrap}
.parts-table th:first-child{border-radius:11px 0 0 0}.parts-table th:last-child{border-radius:0 11px 0 0}
.parts-table tbody tr{transition:background .16s}.parts-table tbody tr:hover{background:#f8fbff}.parts-table tr:last-child td{border-bottom:0}
.table-hint{display:flex;justify-content:flex-end;gap:12px;margin:-2px 2px 8px;color:#9aacba;font-size:10px}.table-hint span:first-child::before{content:'●';margin-right:5px;color:#79a9e7}.table-hint span:last-child::before{content:'↗';margin-right:5px;color:#4b8fe0}
.image-col{width:78px}.image-cell{width:78px;padding-left:10px!important;padding-right:6px!important}.module-thumb{position:relative;display:grid;place-items:center;width:52px;height:52px;padding:7px;border:1px solid #d7e7f5;border-radius:11px;background:linear-gradient(145deg,#eef7ff,#fff);cursor:zoom-in;transition:transform .2s,box-shadow .2s,border-color .2s}.module-thumb:hover{transform:translateY(-1px);border-color:#8ebcf2;box-shadow:0 6px 14px rgba(62,130,220,.16)}.module-thumb img{width:100%;height:100%;object-fit:contain}.module-thumb span{position:absolute;right:3px;bottom:3px;padding:2px 3px;border-radius:4px;background:rgba(30,83,145,.8);color:#fff;font-size:8px;line-height:1;opacity:0;transition:opacity .2s}.module-thumb:hover span,.module-thumb:focus-visible span{opacity:1}.module-thumb:focus-visible{outline:3px solid rgba(63,116,246,.25);outline-offset:2px}
.module-name{display:flex;align-items:center;gap:9px;min-width:170px}.module-name b{display:block;color:#26445d;font-size:13px}.module-name small{display:block;margin-top:4px;color:#9aacba;font-size:10px;font-family:ui-monospace,SFMono-Regular,Menlo,monospace}
.module-glyph{display:grid;place-items:center;width:31px;height:31px;border:1px solid #cfe0f5;border-radius:9px;background:#eef5ff;color:#3d83e4;font-size:11px;font-weight:800}
.type-tags{display:flex;gap:5px;flex-wrap:wrap;min-width:100px}.type-tag{display:inline-flex;align-items:center;padding:4px 7px;border:1px solid #d7e6f5;border-radius:6px;background:#f3f8ff;color:#4774a2;font-size:10px;white-space:nowrap}
.model-cell{max-width:220px;min-width:190px}.model-value{display:inline-flex;max-width:220px;padding:5px 8px;border:1px solid #dce8f5;border-radius:7px;background:#f7faff;color:#395e7b;font-size:11px;line-height:1.45}.model-value.pending{border-style:dashed;background:#fffaf0;color:#aa8651}
.desc-cell{max-width:220px;color:#71879a;line-height:1.5}.status-summary{display:flex;gap:5px;flex-wrap:wrap;min-width:210px}.status-chip{display:inline-flex;align-items:center;padding:4px 7px;border-radius:6px;font-size:10px;font-variant-numeric:tabular-nums;white-space:nowrap}.status-ok{background:#eaf8f2;color:#238f6e}.status-fail{background:#fff0f1;color:#c75566}.status-none{background:#f0f4f8;color:#7b8e9f}
.coverage-number{display:block;color:#2f71d2;font-size:16px;font-variant-numeric:tabular-nums}.coverage-label{display:block;margin-top:3px;color:#9aacba;font-size:10px}.action-col{position:sticky;right:0;text-align:right!important;background:#fff;box-shadow:-7px 0 12px rgba(39,75,108,.07);z-index:2}.parts-table th.action-col{background:#f7faff;z-index:3}.parts-table tbody tr:hover .action-col{background:#f8fbff}.row-del{height:28px;padding:0 10px;border:1px solid #f0cfd5;border-radius:7px;background:#fff7f8;color:#c85a68;cursor:pointer;font-size:11px;transition:background .2s,color .2s}.row-del:hover{background:#fff0f1;color:#b64253}
.parts-foot{margin:12px 2px 0;color:#9aacba;font-size:11px}.empty{text-align:center!important;padding:36px 0!important;color:#94a6b5}.empty-icon{display:block;margin-bottom:7px;color:#79a9e7;font-size:22px}.empty b{display:block;color:#60788f;font-size:13px}.empty small{display:block;margin-top:5px;color:#a1afba;font-size:11px}
.module-preview-backdrop{position:fixed;inset:0;z-index:1000;display:grid;place-items:center;padding:24px;background:rgba(17,37,62,.48);backdrop-filter:blur(5px)}.module-preview-dialog{position:relative;display:grid;grid-template-columns:minmax(220px,360px) minmax(180px,280px);gap:20px;align-items:center;width:min(700px,calc(100vw - 32px));padding:20px;border:1px solid rgba(255,255,255,.8);border-radius:20px;background:rgba(255,255,255,.96);box-shadow:0 24px 70px rgba(25,56,91,.3);animation:module-preview-in .2s ease-out}.module-preview-close{position:absolute;top:10px;right:10px;width:38px;height:38px;border:0;border-radius:50%;background:#edf3fa;color:#58708a;font-size:25px;line-height:1;cursor:pointer}.module-preview-close:hover{background:#e2ecf7;color:#254b70}.module-preview-image{display:grid;place-items:center;min-height:270px;padding:28px;border:1px solid #dbe9f6;border-radius:15px;background:radial-gradient(circle at 50% 42%,#fff 0,#edf6ff 68%,#e5f1fb 100%)}.module-preview-image img{width:min(100%,260px);height:260px;object-fit:contain}.module-preview-info{display:grid;gap:8px;padding:8px}.module-preview-info span{color:#4a91df;font-size:10px;letter-spacing:.12em;font-weight:700}.module-preview-info h3{margin:0;color:#234665;font-size:22px}.module-preview-info p{margin:0;color:#47759b;font-size:12px;line-height:1.55}.module-preview-info small{color:#8095a8;font-size:12px;line-height:1.65}@keyframes module-preview-in{from{opacity:0;transform:translateY(8px) scale(.98)}to{opacity:1;transform:none}}
.baseline-strip{margin-top:16px;padding:14px 15px;border:1px solid #e0eaf4;border-radius:12px;background:linear-gradient(135deg,#f8fbff,#f3f8fd)}.baseline-head{display:flex;align-items:center;justify-content:space-between;gap:12px}.baseline-head b{display:block;color:#31516b;font-size:13px}.baseline-head small{display:block;margin-top:4px;color:#91a4b5;font-size:11px}.baseline-head>span{padding:4px 8px;border-radius:6px;background:#e8f2ff;color:#4a84c7;font-size:10px;font-weight:700}.baseline-grid{display:grid;grid-template-columns:repeat(5,minmax(0,1fr));gap:8px;margin-top:12px}.baseline-grid article{min-width:0;padding:10px;border:1px solid #e2ebf4;border-radius:9px;background:rgba(255,255,255,.78)}.baseline-grid article small{display:block;color:#8aa0b2;font-size:10px}.baseline-grid article strong{display:block;margin-top:5px;color:#3d5e77;font-size:11px;line-height:1.45;font-weight:600}.baseline-strip>p{margin:11px 0 0;color:#9aacba;font-size:10px}
.sr-only{position:absolute;width:1px;height:1px;padding:0;margin:-1px;overflow:hidden;clip:rect(0,0,0,0);white-space:nowrap;border:0}
@media(max-width:900px){.module-kpis{grid-template-columns:repeat(2,minmax(0,1fr))}.parts-shell{margin:10px;padding:13px}.parts-tools{justify-content:flex-start}.search-box input{width:190px}}
@media(max-width:900px){.baseline-grid{grid-template-columns:repeat(2,minmax(0,1fr))}}
@media(max-width:560px){.module-kpis{grid-template-columns:1fr 1fr;gap:8px;padding:10px 10px 0}.kpi-card{min-height:80px;padding:12px}.kpi-card strong{font-size:22px}.parts-toolbar p{line-height:1.5}.parts-tools{width:100%}.sort-box{flex:1}.sort-box select{flex:1}.add-btn{width:100%}}
@media(max-width:680px){.module-preview-dialog{grid-template-columns:1fr;gap:10px;padding:16px}.module-preview-image{min-height:220px}.module-preview-image img{height:210px}.module-preview-info{padding:2px 6px 8px}.module-preview-info h3{font-size:18px}}
</style>
