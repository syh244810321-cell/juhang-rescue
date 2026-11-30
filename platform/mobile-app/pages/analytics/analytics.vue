<script setup>
import { computed, onMounted, onUnmounted, ref, watch } from 'vue'
import { request } from '../../utils/request.js'
import TrendChart from '../../components/TrendChart.vue'
import DonutChart from '../../components/DonutChart.vue'

const devices = ref([]), history = ref([]), events = ref([]), tasks = ref([])
const selectedId = ref(''), hours = ref(6), loading = ref(false), lastUpdated = ref(null), historyFallback = ref(false)
let timer
const deviceOptions = computed(() => devices.value.map(item => item.deviceId))
const selected = computed(() => devices.value.find(item => item.deviceId === selectedId.value) || devices.value[0] || null)
const labels = computed(() => history.value.map(item => item.reportedAt ? new Date(item.reportedAt).toLocaleTimeString([], { hour:'2-digit', minute:'2-digit' }) : '').slice(-80))
const heartData = computed(() => history.value.map(item => item.heartRate).filter(Number.isFinite).slice(-80))
const spo2Data = computed(() => history.value.map(item => item.spo2).filter(Number.isFinite).slice(-80))
const tempData = computed(() => history.value.map(item => item.temperature).filter(Number.isFinite).slice(-80))
const humidityData = computed(() => history.value.map(item => item.humidity).filter(Number.isFinite).slice(-80))
const eventItems = computed(() => {
  const names = { SOS: 'SOS', VISION: '视觉识别', GEOFENCE: '围栏', MANUAL_REPORT: '人工上报', FALL: '跌倒' }
  const colors = ['#e5484d','#2457e6','#16a6b6','#d98218','#7f56d9']
  const counts = {}
  events.value.forEach(item => { counts[item.type] = (counts[item.type] || 0) + 1 })
  return Object.entries(counts).sort((a,b) => b[1]-a[1]).slice(0,5).map(([key,value],index) => ({ label:names[key] || key, value, color:colors[index] }))
})
const taskCounts = computed(() => [
  { key:'PENDING', label:'待执行', color:'#d98218', value:tasks.value.filter(item=>item.status==='PENDING').length },
  { key:'IN_PROGRESS', label:'执行中', color:'#2457e6', value:tasks.value.filter(item=>item.status==='IN_PROGRESS').length },
  { key:'DONE', label:'已完成', color:'#178c61', value:tasks.value.filter(item=>item.status==='DONE').length },
  { key:'CANCELLED', label:'已取消', color:'#98a2b3', value:tasks.value.filter(item=>item.status==='CANCELLED').length },
])
const taskTotal = computed(() => Math.max(1, taskCounts.value.reduce((sum,item)=>sum+item.value,0)))
const alerts = computed(() => selected.value?.alerts || [])
// 设备最新遥测的"陈旧度"（分钟）。SQL 表里没有最近一小时的数据时，明确告诉用户设备已离线，
// 避免误以为是 App 没拿到数据。
const stalenessMinutes = computed(() => {
  const ts = selected.value?.timestamp
  if (!ts) return null
  const ms = Date.now() - new Date(ts).getTime()
  return Number.isFinite(ms) ? Math.max(0, Math.floor(ms / 60000)) : null
})
const isStale = computed(() => stalenessMinutes.value != null && stalenessMinutes.value > 60)
// 传感器"未就绪"判定：心率血氧=0 在救援服固件里通常代表 MAX3010x 没读到 PPG 信号，
// 比 0 更准确的呈现是显示 --，否则 0 会让人误以为"心跳 0 次"。
// 当 /devices/latest 当前值无效（离线/陈旧/传感器未就绪）时，从历史记录里取最近一条有效值，
// 与网页端 DataVizView 的 fallback 行为对齐，避免用户看到全 -- 以为没数据。
const latestHistoryRecord = computed(() => {
  if (!history.value.length) return null
  return [...history.value].sort((a, b) => new Date(b.reportedAt) - new Date(a.reportedAt))[0]
})
function effectiveValue(field, positive = false) {
  const live = selected.value?.[field]
  if (Number.isFinite(live) && (!positive || live > 0)) return live
  const hist = latestHistoryRecord.value?.[field]
  if (Number.isFinite(hist) && (!positive || hist > 0)) return hist
  return null
}
const heartDisplay = computed(() => {
  const v = effectiveValue('heartRate', true)
  return v != null ? v : '--'
})
const spo2Display = computed(() => {
  const v = effectiveValue('spo2', true)
  return v != null ? v : '--'
})

function stat(data) {
  const list = data.filter(Number.isFinite)
  if (!list.length) return { avg:'--', min:'--', max:'--' }
  return { avg:(list.reduce((a,b)=>a+b,0)/list.length).toFixed(1), min:Math.min(...list), max:Math.max(...list) }
}
const heartStat = computed(() => stat(heartData.value)), oxygenStat = computed(() => stat(spo2Data.value))
function clock(value) { return value ? new Date(value).toLocaleTimeString([], {hour:'2-digit',minute:'2-digit'}) : '--:--' }
async function loadHistory() {
  if (!selectedId.value) { history.value=[]; historyFallback.value=false; return }
  try {
    historyFallback.value = false
    let data = await request(`/devices/${selectedId.value}/sensor-history?hours=${hours.value}`)
    // 当前所选时段没有数据：回退读取数据库里该设备的全部历史，与网页端行为对齐
    if (!data.length && hours.value > 0) {
      const all = await request(`/devices/${selectedId.value}/sensor-history?hours=-1`)
      if (all.length) {
        data = all
        historyFallback.value = true
      }
    }
    history.value = data
  } catch(e) {
    history.value=[]
    historyFallback.value=false
  }
}
async function refresh() {
  loading.value = true
  try {
    const [latest, recent, dispatches] = await Promise.all([request('/devices/latest'), request('/events'), request('/dispatches')])
    devices.value=latest; events.value=recent; tasks.value=dispatches
    if (!deviceOptions.value.includes(selectedId.value)) selectedId.value=deviceOptions.value[0] || ''
    await loadHistory(); lastUpdated.value=new Date()
  } catch(e) {} finally { loading.value=false }
}
watch([selectedId,hours], loadHistory)
onMounted(()=>{ refresh(); timer=setInterval(refresh,10000) })
onUnmounted(()=>clearInterval(timer))
</script>

<template>
  <view class="screen analytics-screen">
    <view class="screen-head">
      <view><text class="screen-title">数据洞察</text><text class="screen-subtitle">真实遥测 · 更新于 {{ clock(lastUpdated) }}</text></view>
      <picker :range="deviceOptions" @change="event => selectedId = deviceOptions[event.detail.value]"><view class="device-picker"><image src="/static/icons/device.svg"/><text>{{ selectedId || '选择设备' }}</text><text>⌄</text></view></picker>
    </view>

    <view class="periods"><text v-for="item in [{v:1,l:'1小时'},{v:6,l:'6小时'},{v:24,l:'24小时'},{v:168,l:'7天'}]" :key="item.v" :class="{ active: hours===item.v }" @click="hours=item.v">{{ item.l }}</text></view>

    <view v-if="alerts.length" class="alert-summary"><image src="/static/icons/alert.svg"/><view><strong>当前设备需要关注</strong><text>{{ alerts.join(' · ') }}</text></view></view>
    <view v-else-if="isStale" class="stale-summary"><image src="/static/icons/clock.svg"/><view><strong>设备已 {{ stalenessMinutes }} 分钟未上报</strong><text>最近一次遥测：{{ selected?.timestamp ? new Date(selected.timestamp).toLocaleString() : '无记录' }}</text></view></view>
    <view v-if="historyFallback" class="fallback-summary"><image src="/static/icons/info.svg"/><view><strong>当前设备未上报新数据</strong><text>已展示数据库中的历史记录（最近一次：{{ latestHistoryRecord?.reportedAt ? new Date(latestHistoryRecord.reportedAt).toLocaleString() : '未知' }}）</text></view></view>

    <view class="surface vital-card">
      <view class="card-head"><view><strong>生命体征趋势</strong><text>{{ selectedId || '尚未选择设备' }}</text></view><view class="legend"><view><text class="heart"></text><text>心率</text></view><view><text class="oxygen"></text><text>血氧</text></view></view></view>
      <view class="current-grid">
        <view><text>当前心率</text><strong class="numeric">{{ heartDisplay }}<small>bpm</small></strong><text>平均 {{ heartStat.avg }}</text></view>
        <view><text>当前血氧</text><strong class="numeric">{{ spo2Display }}<small>%</small></strong><text>平均 {{ oxygenStat.avg }}</text></view>
      </view>
      <TrendChart :series="[{name:'心率',data:heartData,color:'#2457e6',fill:'rgba(36,87,230,.16)'},{name:'血氧',data:spo2Data,color:'#e5484d',dashed:true}]" :labels="labels" :height="190" aria-label="心率与血氧趋势" />
      <view v-if="!heartData.length && !spo2Data.length && !loading" class="chart-empty"><text>该时段暂无设备上报</text></view>
      <view class="range-row"><text>心率范围 <strong>{{ heartStat.min }}–{{ heartStat.max }}</strong></text><text>血氧范围 <strong>{{ oxygenStat.min }}–{{ oxygenStat.max }}</strong></text></view>
    </view>

    <view class="surface environment-card">
      <view class="card-head"><view><strong>环境趋势</strong><text>环境温度与相对湿度</text></view><view class="legend"><view><text class="temp"></text><text>温度</text></view><view><text class="humid"></text><text>湿度</text></view></view></view>
      <TrendChart :series="[{name:'温度',data:tempData,color:'#d98218',fill:'rgba(217,130,24,.14)'},{name:'湿度',data:humidityData,color:'#16a6b6',dashed:true}]" :labels="labels" :height="165" aria-label="温度与湿度趋势" />
      <view v-if="!tempData.length && !humidityData.length && !loading" class="chart-empty"><text>该时段暂无设备上报</text></view>
    </view>

    <view class="analytics-grid">
      <view class="surface breakdown"><view class="mini-title"><strong>事件构成</strong><text>最近记录</text></view><DonutChart :items="eventItems" center-label="事件" /></view>
      <view class="surface task-progress"><view class="mini-title"><strong>任务进度</strong><text>{{ tasks.length }} 项</text></view><view class="stacked"><text v-for="item in taskCounts" :key="item.key" :style="{width:`${item.value/taskTotal*100}%`,background:item.color}"></text></view><view class="task-legend"><view v-for="item in taskCounts" :key="item.key"><view><text class="task-dot" :style="{background:item.color}"></text><text>{{ item.label }}</text></view><strong>{{ item.value }}</strong></view></view></view>
    </view>

    <view v-if="!devices.length" class="surface empty-panel"><image src="/static/icons/empty.svg"/><strong>暂时没有遥测数据</strong><text>页面不会制造演示数字。设备开始上报后，趋势、范围和异常标记会自动出现。</text></view>
  </view>
</template>

<style>
.analytics-screen { padding-bottom: 50rpx; }
.chart-empty{display:flex;align-items:center;justify-content:center;height:120rpx;color:#8a94a6;font-size:21rpx}
.device-picker { display:flex; max-width:260rpx; min-height:70rpx; align-items:center; gap:8rpx; padding:0 16rpx; border:1rpx solid #dce4ee; border-radius:18rpx; background:#fff; }
.device-picker image{width:32rpx;height:32rpx}.device-picker text:nth-child(2){max-width:150rpx;overflow:hidden;color:#344054;font-size:21rpx;text-overflow:ellipsis;white-space:nowrap}.device-picker text:last-child{color:#8a94a6}
.periods{display:grid;grid-template-columns:repeat(4,1fr);gap:7rpx;margin-bottom:18rpx;padding:7rpx;border-radius:18rpx;background:#e9edf2}.periods text{padding:14rpx 4rpx;border-radius:13rpx;color:#667085;text-align:center;font-size:21rpx}.periods .active{color:#172033;background:#fff;box-shadow:0 3rpx 10rpx rgba(23,32,51,.08)}
.alert-summary{display:flex;align-items:center;gap:15rpx;margin-bottom:18rpx;padding:18rpx 20rpx;border:1rpx solid #ffd4d7;border-radius:20rpx;background:#fff0f1}.alert-summary image{width:38rpx;height:38rpx}.alert-summary view{display:flex;flex-direction:column;gap:4rpx}.alert-summary strong{color:#9f2730;font-size:23rpx}.alert-summary text{color:#b5474e;font-size:20rpx}
.stale-summary{display:flex;align-items:center;gap:15rpx;margin-bottom:18rpx;padding:18rpx 20rpx;border:1rpx solid #f0d8a0;border-radius:20rpx;background:#fff8e6}.stale-summary image{width:38rpx;height:38rpx}.stale-summary view{display:flex;flex-direction:column;gap:4rpx}.stale-summary strong{color:#7a4f00;font-size:23rpx}.stale-summary text{color:#a37320;font-size:20rpx}.fallback-summary{display:flex;align-items:center;gap:15rpx;margin-bottom:18rpx;padding:18rpx 20rpx;border:1rpx solid #c7e0f5;border-radius:20rpx;background:#f0f7ff}.fallback-summary image{width:38rpx;height:38rpx}.fallback-summary view{display:flex;flex-direction:column;gap:4rpx}.fallback-summary strong{color:#1d4a7a;font-size:23rpx}.fallback-summary text{color:#4a6d8f;font-size:20rpx}
.vital-card,.environment-card,.breakdown,.task-progress{padding:24rpx}.environment-card{margin-top:18rpx}.card-head{display:flex;align-items:flex-start;justify-content:space-between;gap:18rpx;margin-bottom:16rpx}.card-head view:first-child{display:flex;flex-direction:column;gap:6rpx}.card-head strong,.mini-title strong{color:#172033;font-size:27rpx}.card-head view:first-child text,.mini-title text{color:#8a94a6;font-size:19rpx}.legend{display:flex;flex-wrap:wrap;justify-content:flex-end;gap:10rpx}.legend text{display:flex;align-items:center;gap:6rpx;color:#667085;font-size:18rpx}.legend i{width:17rpx;height:6rpx;border-radius:99rpx}.heart{background:#2457e6}.oxygen{background:#e5484d}.temp{background:#d98218}.humid{background:#16a6b6}
.current-grid{display:grid;grid-template-columns:repeat(3,1fr);margin:10rpx 0 8rpx;padding:18rpx 0;border-top:1rpx solid #edf0f4}.current-grid view{padding:0 15rpx;border-left:1rpx solid #edf0f4}.current-grid view:first-child{padding-left:0;border-left:0}.current-grid text{display:block;color:#8a94a6;font-size:18rpx}.current-grid strong{display:block;margin:7rpx 0 5rpx;color:#172033;font-size:31rpx}.current-grid small{margin-left:3rpx;color:#8a94a6;font-size:16rpx}.range-row{display:flex;justify-content:space-between;gap:18rpx;padding-top:15rpx;border-top:1rpx solid #edf0f4;color:#667085;font-size:19rpx}.range-row strong{color:#344054;font-weight:650}
.analytics-grid{display:grid;grid-template-columns:1fr;gap:18rpx;margin-top:18rpx}.mini-title{display:flex;align-items:flex-end;justify-content:space-between;margin-bottom:22rpx}.stacked{display:flex;height:24rpx;overflow:hidden;border-radius:99rpx;background:#e7ecf2}.stacked text{display:block;height:100%;min-width:0}.task-legend{display:grid;grid-template-columns:1fr 1fr;gap:15rpx 24rpx;margin-top:23rpx}.task-legend view,.task-legend text{display:flex;align-items:center}.task-legend view{justify-content:space-between;color:#667085;font-size:20rpx}.task-legend text{gap:8rpx}.task-legend i{width:12rpx;height:12rpx;border-radius:4rpx}.task-legend strong{color:#172033;font-size:22rpx}
.legend .heart,.legend .oxygen,.legend .temp,.legend .humid{display:inline-block;width:17rpx;height:6rpx;border-radius:99rpx}.legend>view{display:flex;align-items:center;gap:6rpx}.legend>view>text:last-child{color:#667085;font-size:18rpx}.task-legend .task-dot{display:inline-block;width:12rpx;height:12rpx;border-radius:4rpx}
</style>
