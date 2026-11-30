<script setup>
import { computed, onMounted, onUnmounted, ref, watch } from 'vue'
import { request } from '../../utils/request.js'
import { wgsToGcj } from '../../utils/geo.js'
import { clearSessionToken } from '../../utils/auth.js'
import { closeMeetingInvite } from '../../utils/meetingInvite.js'
import { readCache, writeCache } from '../../utils/cache.js'
import TrendChart from '../../components/TrendChart.vue'

const devices = ref([]), presence = ref([]), events = ref([]), tasks = ref([]), history = ref([]), mission = ref(null), weather = ref(null)
const selectedId = ref(''), refreshing = ref(false), weatherLoading = ref(false), weatherError = ref(''), lastUpdated = ref(null), aiLoading = ref(false), aiResult = ref(null), aiError = ref(''), disconnected = ref(false)
const mapCenter = ref({ latitude: 28.0086, longitude: 120.6753 })
let timer, weatherTimer
const presenceById = computed(() => Object.fromEntries(presence.value.map(item => [item.deviceId, item])))
const deviceCards = computed(() => {
  const ids = new Set([...devices.value.map(item => item.deviceId), ...presence.value.map(item => item.deviceId)])
  return [...ids].map(deviceId => {
    const data = devices.value.find(item => item.deviceId === deviceId) || { deviceId }
    const seen = presenceById.value[deviceId]?.lastSeenAt
    const seconds = seen ? Math.max(0, Math.floor((Date.now() - new Date(seen).getTime()) / 1000)) : null
    return { ...data, seconds, online: presenceById.value[deviceId]?.status === 'ONLINE' && seconds !== null && seconds <= 75 }
  })
})
const onlineCount = computed(() => deviceCards.value.filter(item => item.online).length)
const onlineRate = computed(() => deviceCards.value.length ? Math.round(onlineCount.value / deviceCards.value.length * 100) : 0)
const selected = computed(() => deviceCards.value.find(item => item.deviceId === selectedId.value) || deviceCards.value[0] || null)
const openEvents = computed(() => events.value.filter(item => item.status !== 'RESOLVED').sort((a,b)=>new Date(b.occurredAt)-new Date(a.occurredAt)))
const urgent = computed(() => openEvents.value.find(item => item.type === 'SOS' || item.severity === 'CRITICAL'))
const visionEvents = computed(() => openEvents.value.filter(item => item.type === 'VISION'))
const missionTargets = computed(() => (mission.value?.detectTargets || []).map(item => ({ person: '人员', cat: '猫', dog: '狗' }[item] || item)))
const activeTasks = computed(() => tasks.value.filter(item => !['DONE','CANCELLED'].includes(item.status)))
const doneTasks = computed(() => tasks.value.filter(item => item.status === 'DONE'))
const markers = computed(() => deviceCards.value.filter(item => item.latitude != null && item.longitude != null).map((item,index)=>{
  const point=wgsToGcj(item.longitude,item.latitude)
  return {id:index+1,latitude:point.lat,longitude:point.lng,width:28,height:28,iconPath:'/static/tabbar/map-active.png',title:item.deviceId}
}))
const heartData = computed(() => history.value.map(item=>item.heartRate).filter(Number.isFinite).slice(-60))
const spo2Data = computed(() => history.value.map(item=>item.spo2).filter(Number.isFinite).slice(-60))
const historyLabels = computed(() => history.value.map(item=>item.reportedAt ? new Date(item.reportedAt).toLocaleTimeString([],{hour:'2-digit',minute:'2-digit'}) : '').slice(-60))
const eventTrend = computed(() => {
  const now=Date.now()
  return Array.from({length:6},(_,index)=>{
    const start=now-(6-index)*3600000, end=start+3600000
    return events.value.filter(item=>{const time=new Date(item.occurredAt).getTime();return time>=start&&time<end}).length
  })
})
const eventLabels = computed(() => Array.from({length:6},(_,index)=>`${(new Date().getHours()-5+index+24)%24}:00`))
const taskProgress = computed(() => tasks.value.length ? Math.round(doneTasks.value.length/tasks.value.length*100) : 0)
const weatherIcon = computed(() => {
  const code = Number(weather.value?.current?.code)
  if (code >= 11 && code <= 18) return '/static/icons/weather-storm.svg'
  if (code === 30 || code === 31) return '/static/icons/weather-fog.svg'
  if (code >= 19 && code <= 25) return '/static/icons/weather-snow.svg'
  if (code >= 10 && code <= 18) return '/static/icons/weather-rain.svg'
  if (code === 26 || code === 27 || code === 28 || code === 29 || code === 32 || code >= 33) return '/static/icons/weather-wind.svg'
  if (code === 4 || code === 7 || code === 8 || code === 9) return '/static/icons/weather-cloud.svg'
  return '/static/icons/weather-sun.svg'
})
const weatherDays = computed(() => weather.value?.daily || [])
const weatherHours = computed(() => (weather.value?.hourly || []).slice(0, 8))
const weatherHourLabels = computed(() => weatherHours.value.map(item => item.time ? new Date(item.time).toLocaleTimeString([], { hour: '2-digit', minute: '2-digit' }) : '--'))
const weatherTempData = computed(() => weatherHours.value.map(item => Number(item.temperatureC)).filter(Number.isFinite))
const weatherRainData = computed(() => weatherHours.value.map(item => Number(item.precipitationMm)).filter(Number.isFinite))
const weatherAlarmCount = computed(() => (weather.value?.alarms || []).length)
const weatherMetrics = computed(() => [{ label: '体感', value: weather.value?.current?.feelsLikeC, unit: '℃' }, { label: '湿度', value: weather.value?.current?.humidityPct, unit: '%' }, { label: '风速', value: weather.value?.current?.windSpeedKmh, unit: 'km/h' }, { label: '能见度', value: weather.value?.current?.visibilityKm, unit: 'km' }])
const aiRecommendations = computed(() => (aiResult.value?.recommendations || []).slice(0, 3))
watch(markers,value=>{if(value.length)mapCenter.value={latitude:value[0].latitude,longitude:value[0].longitude}},{immediate:true})
watch(selectedId, () => { loadHistory(); loadWeather() })
function clock(value){return value?new Date(value).toLocaleTimeString([],{hour:'2-digit',minute:'2-digit'}):'--:--'}
function age(seconds){return !Number.isFinite(seconds)?'无心跳':seconds<60?`${seconds} 秒前`:`${Math.floor(seconds/60)} 分钟前`}
function weatherDayLabel(value,index){if(index===0)return'今天';if(index===1)return'明天';if(index===2)return'后天';return value?value.slice(5):'--'}
function weatherTemperature(value){return value == null ? '--' : Number(value).toFixed(0)}
function weatherHourText(value){return value ? new Date(value).toLocaleTimeString([],{hour:'2-digit',minute:'2-digit'}) : '--:--'}
function typeText(value){return({SOS:'SOS 求援',VISION:'视觉识别',GEOFENCE:'围栏告警',MANUAL_REPORT:'人工上报',FALL:'疑似跌倒'})[value]||'现场事件'}
function visionLabel(event){return({person:'疑似人员',cat:'疑似猫',dog:'疑似狗'}[event?.detectedClass]) || (event?.summary || '视觉识别')}
function confidence(event){return Number.isFinite(event?.confidence) ? `${Math.round(event.confidence * 100)}%` : ''}
function go(url){uni.navigateTo({url})}
function logout(){clearSessionToken();closeMeetingInvite();uni.reLaunch({url:'/pages/login/login'})}
async function loadHistory(){if(!selectedId.value){history.value=[];return}try{history.value=await request(`/devices/${selectedId.value}/sensor-history?hours=6`, 'GET', undefined, { silent: true })}catch(e){history.value=[]}}
async function loadWeather(){
  weatherLoading.value=true; weatherError.value=''
  const cacheKey=`weather-${selectedId.value||'default'}`
  try{
    const path=selectedId.value?`/weather/context?deviceId=${encodeURIComponent(selectedId.value)}`:'/weather/context'
    const result=await request(path, 'GET', undefined, { silent: true })
    weather.value=result; writeCache(cacheKey,result)
  }catch(e){
    const cached=readCache(cacheKey)
    if(cached) weather.value=cached
    else weatherError.value='天气服务暂不可用，请稍后刷新。'
  }finally{weatherLoading.value=false}
}
async function refresh(){
  refreshing.value=true
  try{
    const [latest,online,recent,dispatches,currentMission]=await Promise.all([request('/devices/latest','GET',undefined,{silent:true}),request('/devices/presence','GET',undefined,{silent:true}),request('/events','GET',undefined,{silent:true}),request('/dispatches','GET',undefined,{silent:true}),request('/mission-context','GET',undefined,{silent:true})])
    devices.value=latest;presence.value=online;events.value=recent;tasks.value=dispatches;mission.value=currentMission
    writeCache('home', { devices: latest, presence: online, events: recent, tasks: dispatches, mission: currentMission, savedAt: new Date().toISOString() })
    if(!deviceCards.value.some(item=>item.deviceId===selectedId.value))selectedId.value=deviceCards.value[0]?.deviceId||''
    await loadHistory();lastUpdated.value=new Date()
    disconnected.value=false
  }catch(e){
    disconnected.value=true
    const cached=readCache('home'); if(cached){devices.value=cached.devices||[];presence.value=cached.presence||[];events.value=cached.events||[];tasks.value=cached.tasks||[];mission.value=cached.mission||null;lastUpdated.value=cached.savedAt?new Date(cached.savedAt):null}
  }finally{refreshing.value=false}
}
async function analyzeSituation(){
  if(aiLoading.value)return
  aiLoading.value=true; aiError.value=''
  try{aiResult.value=await request('/ai/analyze','POST',{kind:'OVERVIEW',question:'请结合当前天气、未来几小时趋势、气象预警、设备状态和待处置事件，用三句话总结现场，并给出下一步最重要的处置建议。'})
    writeCache('ai-overview',aiResult.value)
  }catch(e){aiError.value='AI 服务暂不可用，建议优先核对待处置事件和设备在线状态。';aiResult.value=readCache('ai-overview')||{summary:aiError.value,recommendations:[]}}
  finally{aiLoading.value=false}
}
onMounted(()=>{aiResult.value=readCache('ai-overview');const cached=readCache('home');if(cached){devices.value=cached.devices||[];presence.value=cached.presence||[];events.value=cached.events||[];tasks.value=cached.tasks||[];mission.value=cached.mission||null;lastUpdated.value=cached.savedAt?new Date(cached.savedAt):null}const cachedWeather=readCache(`weather-${selectedId.value||'default'}`);if(cachedWeather)weather.value=cachedWeather;refresh();loadWeather();timer=setInterval(refresh,6000);weatherTimer=setInterval(loadWeather,600000)})
onUnmounted(()=>{clearInterval(timer);clearInterval(weatherTimer)})
</script>

<template>
  <view class="home-screen">
    <view class="hero">
      <view class="hero-top">
          <view>
            <text class="brand-mark">炬航救援</text>
            <view class="sync"><text class="live-dot"></text><text>{{ lastUpdated ? '指挥链路已连接' : '正在连接指挥链路' }}</text></view>
          </view>
          <view class="hero-right-col">
            <view class="hero-account-actions">
              <button class="hero-logout" hover-class="hero-logout--pressed" @click="go('/pages/account/account')">账号</button>
              <button class="hero-logout" hover-class="hero-logout--pressed" @click="logout">退出</button>
            </view>
            <view class="hero-status-actions">
              <button class="hero-provision" hover-class="hero-provision--pressed" aria-label="进入设备配网" @click="go('/pages/provision/provision')">
                <image src="/static/icons/radio.svg" />
                <text>设备配网</text>
                <text class="provision-arrow">›</text>
              </button>
              <button :class="['hero-sync-button',{ 'is-refreshing': refreshing }]" hover-class="hero-sync-button--pressed" :disabled="refreshing" aria-label="刷新战情数据" @click="refresh">
                <image src="/static/icons/refresh.svg" />
              </button>
            </view>
          </view>
        </view>
      <view class="hero-copy">
        <text>现场态势</text>
        <view class="hero-status-row">
          <strong>{{ urgent ? '存在高危告警' : openEvents.length ? '有事件待处理' : '现场总体平稳' }}</strong>
        </view>
        <view class="hero-meta">
          <small>最后同步 {{ clock(lastUpdated) }} · 数据来自指挥平台</small>
        </view>
      </view>
      <view class="hero-stats"><view><text>设备在线</text><strong class="numeric">{{ onlineCount }}/{{ deviceCards.length }}</strong></view><view><text>待处置</text><strong class="numeric">{{ openEvents.length }}</strong></view><view><text>执行中</text><strong class="numeric">{{ activeTasks.length }}</strong></view></view>
    </view>

    <view class="content">
      <view v-if="disconnected" class="offline-banner"><image src="/static/icons/alert.svg"/><text>指挥平台未连接，当前显示缓存数据。请确认后端已启动，或在「配网」页核对设备连接。</text></view>
      <view v-if="urgent" class="critical-banner" @click="uni.switchTab({url:'/pages/incidents/incidents'})"><image src="/static/icons/alert.svg"/><view><strong>{{ urgent.deviceId }} · {{ typeText(urgent.type) }}</strong><text>{{ urgent.summary || '高危事件等待确认，请立即查看现场情况。' }}</text></view><text class="chevron">›</text></view>
      <view v-else class="safe-banner"><view class="safe-icon"><image src="/static/icons/shield.svg"/></view><view><strong>{{ openEvents.length ? `${openEvents.length} 项事件正在流转` : '当前没有高危告警' }}</strong><text>{{ openEvents.length ? '进入处置中心查看状态与任务指派' : '系统持续监测设备、围栏与生命体征' }}</text></view><text @click="uni.switchTab({url:'/pages/incidents/incidents'})">查看</text></view>

      <view class="surface weather-card" :class="`weather-${(weather?.risk?.level || 'UNKNOWN').toLowerCase()}`">
        <view class="weather-head"><view><text class="eyebrow">FIELD WEATHER</text><strong>现场天气</strong></view><view class="weather-head-actions"><view class="weather-location"><image src="/static/icons/location.svg"/><text>{{ weather?.location?.name || '等待定位' }}</text></view><button class="weather-refresh" :loading="weatherLoading" :disabled="weatherLoading" aria-label="刷新天气" @click="loadWeather"><image src="/static/icons/refresh.svg"/></button></view></view>
        <view v-if="weather?.configured && weather?.current" class="weather-current"><image class="weather-icon" :src="weatherIcon"/><view class="weather-main"><strong>{{ weatherTemperature(weather.current.temperatureC) }}<small>℃</small></strong><text>{{ weather.current.text || '未知天气' }}</text><text>{{ weather.stale ? '缓存数据 · ' : '' }}{{ weather.current.sourceUpdatedAt ? clock(weather.current.sourceUpdatedAt) : '刚刚' }} 更新</text></view><view class="weather-risk"><text>{{ weather.risk?.label || '待评估' }}</text><small>{{ weather.risk?.level === 'HIGH' ? '任务前复核' : weather.risk?.level === 'MEDIUM' ? '注意防护' : '影响较小' }}</small></view></view>
        <view v-else class="weather-empty"><image src="/static/icons/weather-cloud.svg"/><text>{{ weather?.message || weatherError || (weatherLoading ? '正在获取现场天气…' : '等待天气数据') }}</text></view>
        <view v-if="weather?.configured && weather?.current" class="weather-metrics"><view v-for="metric in weatherMetrics" :key="metric.label"><text>{{ metric.label }}</text><strong>{{ metric.value == null ? '--' : weatherTemperature(metric.value) }}<small>{{ metric.unit }}</small></strong></view></view>
        <view v-if="weatherAlarmCount" class="weather-alert"><image src="/static/icons/alert.svg"/><view><strong>{{ weatherAlarmCount }} 条气象预警</strong><text>{{ weather.alarms[0]?.title || '请查看预警详情并重新确认安全边界' }}</text></view></view>
        <view v-if="weather?.configured && weatherHours.length" class="weather-hourly"><view class="weather-subhead"><text>未来 8 小时</text><text>温度趋势</text></view><TrendChart :series="[{data:weatherTempData,color:'#0e86c9',fill:'rgba(14,134,201,.14)'}]" :labels="weatherHourLabels" :height="112" empty-text="暂无逐小时预报" aria-label="未来八小时温度趋势"/><view class="hourly-labels"><text v-for="item in weatherHours" :key="item.time">{{ weatherHourText(item.time) }}</text></view></view>
        <view v-if="weather?.configured && weatherDays.length" class="weather-forecast"><view v-for="(day,index) in weatherDays.slice(0,3)" :key="day.date"><text>{{ weatherDayLabel(day.date,index) }}</text><strong>{{ weatherTemperature(day.highC) }}° <small>/ {{ weatherTemperature(day.lowC) }}°</small></strong><text>{{ day.textDay || '--' }}</text></view></view>
        <text v-if="weather?.risk?.advice" class="weather-advice">{{ weather.risk.advice }}</text>
      </view>

      <view class="surface mission-card"><view class="mission-head"><view><text class="eyebrow">CURRENT MISSION</text><strong>{{ mission?.missionType || '尚未发布任务' }}</strong></view><text class="mission-time">{{ mission?.updatedAt ? `更新 ${clock(mission.updatedAt)}` : '由网站端发布' }}</text></view><text class="mission-scenario">{{ mission?.scenario || '请在网站任务管理中设置本次救援情景。' }}</text><view v-if="missionTargets.length" class="target-chips"><text v-for="target in missionTargets" :key="target">{{ target }}</text></view><text v-if="mission?.constraints" class="mission-constraint">约束：{{ mission.constraints }}</text></view>

      <view class="surface ai-card"><view class="ai-head"><view><text class="eyebrow">AI FIELD BRIEF</text><strong>AI 现场摘要</strong></view><view class="ai-badge"><image src="/static/icons/spark.svg"/><text>结合天气与事件</text></view></view><view v-if="aiResult?.riskLevel" class="ai-risk-row"><text>当前研判</text><text :class="['ai-risk', `ai-risk-${String(aiResult.riskLevel).toLowerCase()}`]">{{ aiResult.riskLevel }}</text></view><text v-if="aiResult" class="ai-summary">{{ aiResult.summary }}</text><text v-else class="ai-placeholder">点击生成一次性现场摘要，AI 会结合天气、设备和事件给出建议，不会自动控制设备。</text><view v-if="aiRecommendations.length" class="ai-recommendations"><view v-for="item in aiRecommendations" :key="item.text"><text class="recommend-dot"></text><text>{{ item.text }}</text></view></view><view class="ai-actions"><button class="primary-button" :loading="aiLoading" :disabled="aiLoading" @click="analyzeSituation">{{ aiLoading ? '分析中…' : '生成现场摘要' }}</button><button class="secondary-button" @click="uni.switchTab({url:'/pages/incidents/incidents'})">查看 {{ visionEvents.length }} 条识别</button></view><text v-if="aiResult?.disclaimer" class="ai-disclaimer">{{ aiResult.disclaimer }}</text></view>

      <view class="metric-grid">
        <view class="surface metric-card online-card"><view class="metric-copy"><text>设备在线率</text><strong class="numeric">{{ onlineRate }}<small>%</small></strong><text>{{ deviceCards.length ? `${onlineCount} 台正常 · ${deviceCards.length-onlineCount} 台需检查` : '等待设备接入' }}</text></view><view class="rate-ring" :style="{background:`conic-gradient(#2457e6 ${onlineRate}%,#e6ebf2 0)`}"><view>{{ onlineRate }}</view></view></view>
        <view class="surface metric-card"><view class="metric-icon alert-icon"><image src="/static/icons/alert.svg"/></view><text>待处置事件</text><strong class="numeric danger-value">{{ openEvents.length }}</strong><text>{{ urgent ? '包含高危事件' : '暂无高危事件' }}</text></view>
        <view class="surface metric-card"><view class="metric-icon task-icon"><image src="/static/icons/task.svg"/></view><text>行动任务</text><strong class="numeric">{{ activeTasks.length }}</strong><text>{{ doneTasks.length }} 项已经完成</text></view>
        <view class="surface metric-card"><view class="metric-icon pulse-icon"><image src="/static/icons/pulse.svg"/></view><text>重点设备</text><strong class="device-value">{{ selected?.deviceId || '--' }}</strong><text>{{ selected ? `${age(selected.seconds)}更新` : '暂无遥测' }}</text></view>
      </view>

      <view class="section-heading"><text>现场分布</text><text @click="uni.switchTab({url:'/pages/map/map'})">打开完整地图 ›</text></view>
      <view class="surface situation-card">
        <map v-if="markers.length" class="overview-map" :latitude="mapCenter.latitude" :longitude="mapCenter.longitude" :scale="15" :markers="markers"/>
        <view v-else class="overview-empty"><view class="overview-grid"></view><image src="/static/icons/location.svg"/><view><strong>等待现场定位</strong><text>设备上报坐标后自动绘制位置和轨迹</text></view></view>
        <view class="situation-footer"><view><view><text class="blue-dot"></text><text>定位 {{ markers.length }}</text></view><view><text class="red-dot"></text><text>告警 {{ openEvents.length }}</text></view><view><text class="green-dot"></text><text>在线 {{ onlineCount }}</text></view></view><text @click="uni.switchTab({url:'/pages/map/map'})">查看详情 ›</text></view>
      </view>

      <view class="section-heading"><text>重点设备</text><picker :range="deviceCards.map(item=>item.deviceId)" @change="event=>selectedId=deviceCards[event.detail.value].deviceId"><text>{{ selected?.deviceId || '选择设备' }} ⌄</text></picker></view>
      <view class="surface vital-card">
        <view class="vital-head"><view><strong>{{ selected?.deviceId || '暂无设备' }}</strong><text :class="selected?.online ? 'status-online' : 'status-offline'">{{ selected?.online ? '在线' : '需要检查' }} · {{ age(selected?.seconds) }}</text></view><button @click="uni.switchTab({url:'/pages/analytics/analytics'})">完整数据 ›</button></view>
        <view class="vital-values"><view><text>心率</text><strong class="numeric">{{ selected?.heartRate ?? '--' }}<small>bpm</small></strong></view><view><text>血氧</text><strong class="numeric">{{ selected?.spo2 ?? '--' }}<small>%</small></strong></view><view><text>温度</text><strong class="numeric">{{ selected?.temperature ?? '--' }}<small>℃</small></strong></view></view>
        <view class="chart-title"><text>近 6 小时趋势</text><view><view><text class="heart-line"></text><text>心率</text></view><view><text class="oxygen-line"></text><text>血氧</text></view></view></view>
        <TrendChart :series="[{data:heartData,color:'#2457e6',fill:'rgba(36,87,230,.14)'},{data:spo2Data,color:'#e5484d',dashed:true}]" :labels="historyLabels" :height="155" aria-label="重点设备心率与血氧趋势" />
      </view>

      <view class="dashboard-row">
        <view class="surface trend-card"><view class="mini-head"><view><strong>事件趋势</strong><text>近 6 小时</text></view><strong class="numeric">{{ events.length }}</strong></view><TrendChart :series="[{data:eventTrend,color:'#d98218',fill:'rgba(217,130,24,.14)'}]" :labels="eventLabels" :height="125" empty-text="该时段没有事件" aria-label="近六小时事件趋势" /></view>
        <view class="surface progress-card"><view class="mini-head"><view><strong>任务完成</strong><text>{{ doneTasks.length }}/{{ tasks.length }}</text></view><strong class="numeric">{{ taskProgress }}%</strong></view><view class="progress-ring" :style="{background:`conic-gradient(#178c61 ${taskProgress}%,#e6ebf2 0)`}"><view><strong>{{ taskProgress }}</strong><text>完成率</text></view></view><text>{{ activeTasks.length }} 项任务仍在执行或等待</text></view>
      </view>

      <view class="section-heading"><text>快捷操作</text><text>现场工作流</text></view>
      <view class="quick-actions"><view @click="go('/pages/action-center/action-center')"><image src="/static/icons/task.svg"/><text>行动任务</text><small>创建与推进</small></view><view @click="go('/pages/camera/camera')"><image src="/static/icons/camera.svg"/><text>现场影像</text><small>抓拍与取证</small></view><view @click="go('/pages/devices/devices')"><image src="/static/icons/device.svg"/><text>设备管理</text><small>轨迹与状态</small></view><view @click="go('/pages/provision/provision')"><image src="/static/icons/radio.svg"/><text>设备配网</text><small>接入现场网络</small></view><view @click="uni.switchTab({url:'/pages/analytics/analytics'})"><image src="/static/icons/chart.svg"/><text>数据分析</text><small>趋势与构成</small></view></view>

      <view class="section-heading"><text>最新事件</text><text @click="uni.switchTab({url:'/pages/incidents/incidents'})">全部 {{ events.length }} 项 ›</text></view>
      <view v-if="openEvents.length" class="surface event-list"><view v-for="item in openEvents.slice(0,3)" :key="item.id" @click="uni.switchTab({url:'/pages/incidents/incidents'})"><text :class="['event-mark', item.severity==='CRITICAL'?'critical':'normal']"></text><view><strong>{{ item.type==='VISION' ? visionLabel(item) : typeText(item.type) }} · {{ item.deviceId }}</strong><text>{{ item.type==='VISION' && confidence(item) ? `置信度 ${confidence(item)} · ` : '' }}{{ item.summary || '等待现场确认' }}</text></view><text>{{ clock(item.occurredAt) }}</text></view></view>
      <view v-else class="surface empty-panel small-empty"><image src="/static/icons/empty.svg"/><strong>没有待处置事件</strong><text>新告警与人工上报会自动进入处置中心。</text></view>
    </view>
  </view>
</template>

<style>
.home-screen{min-height:100vh;background:#f4f6f8;color:#172033}.hero{padding:calc(var(--status-bar-height) + 26rpx) 28rpx 42rpx;border-radius:0 0 42rpx 42rpx;color:#fff;background:linear-gradient(145deg,#101b2d 0%,#172943 70%,#1f3f68 100%)}.hero-top{display:flex;align-items:flex-start;justify-content:space-between}.brand-mark{display:block;font-size:28rpx;font-weight:720}.sync{display:block;margin-top:7rpx;color:#b9c7d8;font-size:19rpx}.live-dot{display:inline-block;width:11rpx;height:11rpx;margin-right:8rpx;border-radius:50%;background:#56d39b;box-shadow:0 0 0 7rpx rgba(86,211,155,.1)}.hero-refresh{display:flex;width:72rpx;height:72rpx;align-items:center;justify-content:center;padding:0;border-radius:23rpx;background:rgba(255,255,255,.1)}.hero-refresh image{width:35rpx;height:35rpx}.hero-copy{display:flex;flex-direction:column;margin-top:42rpx}.hero-copy>text{color:#aebdd0;font-size:21rpx}.hero-copy strong{margin-top:8rpx;font-size:42rpx;line-height:1.2}.hero-copy small{margin-top:10rpx;color:#91a3b9;font-size:19rpx}.hero-stats{display:grid;grid-template-columns:repeat(3,1fr);margin-top:34rpx;padding-top:24rpx;border-top:1rpx solid rgba(255,255,255,.12)}.hero-stats view{padding-left:24rpx;border-left:1rpx solid rgba(255,255,255,.12)}.hero-stats view:first-child{padding-left:0;border-left:0}.hero-stats text,.hero-stats strong{display:block}.hero-stats text{color:#99aac0;font-size:19rpx}.hero-stats strong{margin-top:7rpx;font-size:30rpx}.content{padding:22rpx 28rpx 54rpx}.critical-banner,.safe-banner{display:flex;align-items:center;gap:16rpx;border-radius:24rpx;padding:20rpx}.critical-banner{color:#9f2730;border:1rpx solid #ffd2d6;background:#fff0f1}.critical-banner>image{width:44rpx;height:44rpx}.critical-banner>view,.safe-banner>view:nth-child(2){display:flex;min-width:0;flex:1;flex-direction:column;gap:5rpx}.critical-banner strong,.safe-banner strong{font-size:24rpx}.critical-banner view text,.safe-banner view text{overflow:hidden;color:#a34b52;font-size:20rpx;text-overflow:ellipsis;white-space:nowrap}.chevron{font-size:40rpx}.safe-banner{border:1rpx solid #d7eee5;background:#f1faf6}.safe-icon{display:flex;width:54rpx;height:54rpx;align-items:center;justify-content:center;border-radius:18rpx;background:#e2f5ed}.safe-icon image{width:34rpx;height:34rpx}.safe-banner strong{color:#116c4b}.safe-banner view text{color:#56806f}.safe-banner>text:last-child{color:#178c61;font-size:21rpx}.metric-grid{display:grid;grid-template-columns:1fr 1fr;gap:14rpx;margin-top:18rpx}.metric-card{position:relative;display:flex;min-height:190rpx;flex-direction:column;padding:22rpx}.metric-card>text{color:#667085;font-size:20rpx}.metric-card>strong{margin:10rpx 0 7rpx;color:#172033;font-size:40rpx}.metric-card small{margin-left:3rpx;color:#8a94a6;font-size:18rpx}.metric-card>text:last-child{font-size:18rpx}.danger-value{color:#d93843!important}.device-value{overflow:hidden;font-size:27rpx!important;text-overflow:ellipsis;white-space:nowrap}.metric-icon{position:absolute;right:18rpx;top:18rpx;display:flex;width:48rpx;height:48rpx;align-items:center;justify-content:center;border-radius:16rpx}.metric-icon image{width:30rpx;height:30rpx}.alert-icon{background:#fff0f1}.task-icon{background:#eaf0ff}.pulse-icon{background:#eaf8f2}.online-card{display:flex;flex-direction:row;align-items:center;justify-content:space-between}.metric-copy{display:flex;min-width:0;flex:1;flex-direction:column}.metric-copy>text{color:#667085;font-size:20rpx}.metric-copy>strong{margin:9rpx 0 6rpx;color:#172033;font-size:40rpx}.metric-copy>text:last-child{font-size:18rpx}.rate-ring{display:flex;width:96rpx;height:96rpx;flex:0 0 96rpx;align-items:center;justify-content:center;padding:13rpx;border-radius:50%}.rate-ring view{display:flex;width:100%;height:100%;align-items:center;justify-content:center;border-radius:50%;color:#2457e6;background:#fff;font-size:20rpx;font-weight:700}.section-heading>text:last-child,.section-heading picker text{color:#2457e6!important}.situation-card{overflow:hidden}.overview-map,.overview-empty{width:100%;height:330rpx}.overview-empty{position:relative;display:flex;overflow:hidden;align-items:center;justify-content:center;gap:18rpx;background:linear-gradient(145deg,#eaf1fb,#f8fbff)}.overview-grid{position:absolute;inset:0;opacity:.48;background-image:linear-gradient(#d6e0eb 1rpx,transparent 1rpx),linear-gradient(90deg,#d6e0eb 1rpx,transparent 1rpx);background-size:48rpx 48rpx}.overview-empty image{z-index:1;width:58rpx;height:58rpx}.overview-empty>view:last-child{z-index:1;display:flex;flex-direction:column;gap:6rpx}.overview-empty strong{font-size:25rpx}.overview-empty text{color:#667085;font-size:19rpx}.situation-footer{display:flex;min-height:82rpx;align-items:center;justify-content:space-between;padding:0 22rpx}.situation-footer>view{display:flex;gap:16rpx}.situation-footer text{display:flex;align-items:center;gap:7rpx;color:#667085;font-size:19rpx}.situation-footer>text{color:#2457e6}.situation-footer i{width:11rpx;height:11rpx;border-radius:50%}.blue-dot{background:#2457e6}.red-dot{background:#e5484d}.green-dot{background:#178c61}.vital-card{padding:24rpx}.vital-head{display:flex;align-items:flex-start;justify-content:space-between;gap:18rpx}.vital-head>view{display:flex;flex-direction:column;gap:6rpx}.vital-head strong{font-size:28rpx}.vital-head view text{font-size:19rpx}.status-online{color:#178c61}.status-offline{color:#b54708}.vital-head button{min-height:58rpx;padding:0 14rpx;border-radius:14rpx;color:#2457e6;background:#eaf0ff;font-size:19rpx}.vital-values{display:grid;grid-template-columns:repeat(3,1fr);margin:22rpx 0 16rpx;padding:20rpx 0;border-top:1rpx solid #edf0f4;border-bottom:1rpx solid #edf0f4}.vital-values view{padding-left:17rpx;border-left:1rpx solid #edf0f4}.vital-values view:first-child{padding-left:0;border-left:0}.vital-values text{display:block;color:#667085;font-size:18rpx}.vital-values strong{display:block;margin-top:7rpx;font-size:31rpx}.vital-values small{margin-left:3rpx;color:#8a94a6;font-size:16rpx}.chart-title,.chart-title>view,.chart-title view text{display:flex;align-items:center}.chart-title{justify-content:space-between;margin-bottom:4rpx}.chart-title>text{color:#344054;font-size:21rpx;font-weight:650}.chart-title>view{gap:12rpx}.chart-title view text{gap:5rpx;color:#667085;font-size:17rpx}.chart-title i{width:15rpx;height:5rpx;border-radius:99rpx}.heart-line{background:#2457e6}.oxygen-line{background:#e5484d}.dashboard-row{display:grid;grid-template-columns:1fr 1fr;gap:14rpx;margin-top:18rpx}.trend-card,.progress-card{min-width:0;padding:20rpx}.mini-head{display:flex;align-items:flex-start;justify-content:space-between}.mini-head>view{display:flex;flex-direction:column;gap:3rpx}.mini-head strong{font-size:23rpx}.mini-head text{color:#8a94a6;font-size:17rpx}.mini-head>strong{color:#172033;font-size:25rpx}.progress-card{display:flex;align-items:center;flex-direction:column}.progress-card .mini-head{width:100%}.progress-ring{display:flex;width:126rpx;height:126rpx;align-items:center;justify-content:center;margin:23rpx 0 16rpx;padding:16rpx;border-radius:50%}.progress-ring>view{display:flex;width:100%;height:100%;align-items:center;justify-content:center;flex-direction:column;border-radius:50%;background:#fff}.progress-ring strong{font-size:25rpx}.progress-ring text{color:#8a94a6;font-size:15rpx}.progress-card>text{color:#667085;text-align:center;font-size:17rpx;line-height:1.4}.quick-actions{display:grid;grid-template-columns:1fr 1fr;gap:14rpx}.quick-actions>view{display:grid;grid-template-columns:58rpx 1fr;grid-template-rows:auto auto;column-gap:14rpx;align-items:center;padding:20rpx;border:1rpx solid #e2e7ee;border-radius:22rpx;background:#fff}.quick-actions image{grid-row:1/3;width:52rpx;height:52rpx;padding:10rpx;border-radius:17rpx;background:#eef3ff}.quick-actions text{font-size:23rpx;font-weight:650}.quick-actions small{color:#8a94a6;font-size:17rpx}.event-list{padding:0 22rpx}.event-list>view{display:flex;min-height:96rpx;align-items:center;gap:14rpx;border-top:1rpx solid #edf0f4}.event-list>view:first-child{border-top:0}.event-mark{width:10rpx;height:42rpx;flex:0 0 10rpx;border-radius:99rpx}.event-mark.critical{background:#e5484d}.event-mark.normal{background:#d98218}.event-list view>view{display:flex;min-width:0;flex:1;flex-direction:column;gap:5rpx}.event-list strong{font-size:21rpx}.event-list view view text{overflow:hidden;color:#667085;font-size:18rpx;text-overflow:ellipsis;white-space:nowrap}.event-list>view>text:last-child{color:#8a94a6;font-size:17rpx}.small-empty{min-height:240rpx}.small-empty image{width:62rpx;height:62rpx}
.situation-footer .blue-dot,.situation-footer .red-dot,.situation-footer .green-dot{display:inline-block;width:11rpx;height:11rpx;border-radius:50%}.chart-title .heart-line,.chart-title .oxygen-line{display:inline-block;width:15rpx;height:5rpx;border-radius:99rpx}
.weather-card{margin-top:18rpx;padding:22rpx;border:1rpx solid #dce6ef;background:linear-gradient(145deg,#f9fcff,#eef7fb)}.weather-card.weather-high{border-color:#f5c6a8;background:linear-gradient(145deg,#fffaf5,#fff1e7)}.weather-card.weather-medium{border-color:#f1ddae;background:linear-gradient(145deg,#fffdf4,#fff8df)}.weather-head{display:flex;align-items:center;justify-content:space-between;gap:16rpx}.weather-head>view:first-child{display:flex;flex-direction:column;gap:5rpx}.weather-head strong{font-size:27rpx}.weather-location{display:flex;align-items:center;gap:5rpx;color:#667085;font-size:19rpx}.weather-location image{width:24rpx;height:24rpx}.weather-current{display:flex;align-items:center;gap:16rpx;margin-top:18rpx}.weather-icon{width:76rpx;height:76rpx;flex:0 0 76rpx;padding:12rpx;border-radius:22rpx;background:rgba(255,255,255,.72)}.weather-main{display:flex;min-width:0;flex:1;flex-direction:column;gap:3rpx}.weather-main>strong{color:#172033;font-size:42rpx;line-height:1}.weather-main>strong small{margin-left:3rpx;color:#667085;font-size:19rpx}.weather-main>text:first-of-type{color:#344054;font-size:22rpx}.weather-main>text:last-child{color:#8a94a6;font-size:17rpx}.weather-risk{display:flex;min-width:88rpx;align-items:flex-end;flex-direction:column;gap:4rpx}.weather-risk text{padding:6rpx 10rpx;border-radius:99rpx;color:#178c61;background:#eaf8f2;font-size:18rpx;font-weight:650}.weather-medium .weather-risk text{color:#9a5b0b;background:#fff2c7}.weather-high .weather-risk text{color:#b54708;background:#ffe5d3}.weather-risk small{color:#8a94a6;font-size:16rpx}.weather-forecast{display:grid;grid-template-columns:repeat(3,1fr);gap:8rpx;margin-top:18rpx;padding-top:16rpx;border-top:1rpx solid rgba(147,174,198,.28)}.weather-forecast view{display:flex;min-width:0;align-items:center;flex-direction:column;gap:5rpx;padding:0 5rpx;border-left:1rpx solid rgba(147,174,198,.23)}.weather-forecast view:first-child{padding-left:0;border-left:0}.weather-forecast text{overflow:hidden;max-width:100%;color:#667085;font-size:17rpx;text-overflow:ellipsis;white-space:nowrap}.weather-forecast strong{color:#344054;font-size:21rpx}.weather-forecast strong small{color:#8a94a6;font-size:16rpx;font-weight:500}.weather-advice{display:block;margin-top:14rpx;padding-top:13rpx;border-top:1rpx dashed rgba(147,174,198,.35);color:#667085;font-size:18rpx;line-height:1.45}.weather-empty{display:flex;min-height:82rpx;align-items:center;gap:13rpx;margin-top:14rpx;color:#8a94a6;font-size:19rpx}.weather-empty image{width:44rpx;height:44rpx;opacity:.7}
.hero-status-row{display:flex;align-items:center;justify-content:space-between;gap:20rpx;margin-top:8rpx}.hero-status-row>strong{min-width:0;flex:1;margin-top:0}.hero-provision{display:flex;min-width:184rpx;min-height:88rpx;flex:0 0 auto;align-items:center;justify-content:center;gap:9rpx;margin:0;padding:0 16rpx;border:1rpx solid rgba(255,255,255,.18);border-radius:22rpx;color:#fff;background:rgba(255,255,255,.1);box-shadow:0 10rpx 26rpx rgba(2,6,23,.12);font-size:21rpx;font-weight:650;line-height:1;transition:opacity .18s ease,background-color .18s ease}.hero-provision::after{border:0}.hero-provision image{width:34rpx;height:34rpx;flex:0 0 34rpx}.hero-provision text{color:#fff;white-space:nowrap}.hero-provision .provision-arrow{color:#aebdd0;font-size:30rpx;font-weight:400}.hero-provision--pressed{opacity:.82;background:rgba(255,255,255,.18)}.hero-meta{display:flex;min-height:88rpx;align-items:center;justify-content:space-between;gap:18rpx}.hero-meta small{min-width:0;margin-top:0;flex:1}.hero-sync-button{display:flex;min-width:136rpx;min-height:88rpx;flex:0 0 auto;align-items:center;justify-content:center;gap:8rpx;margin:0;padding:0 16rpx;border:1rpx solid rgba(255,255,255,.14);border-radius:20rpx;color:#dce7f4;background:rgba(255,255,255,.07);font-size:20rpx;line-height:1;transition:opacity .18s ease,background-color .18s ease}.hero-sync-button::after{border:0}.hero-sync-button image{width:29rpx;height:29rpx}.hero-sync-button text{color:#dce7f4;white-space:nowrap}.hero-sync-button[disabled]{opacity:.62;color:#dce7f4;background:rgba(255,255,255,.07)}.hero-sync-button--pressed{opacity:.8;background:rgba(255,255,255,.14)}.hero-sync-button.is-refreshing image{animation:hero-spin .8s linear infinite}@keyframes hero-spin{to{transform:rotate(360deg)}}@media (prefers-reduced-motion:reduce){.hero-sync-button{transition:none}.hero-sync-button.is-refreshing image{animation:none}}
.hero-status-row{gap:14rpx}.hero-status-actions{display:flex;align-items:center;gap:10rpx;flex:0 0 auto}.hero-right-col{display:flex;flex-direction:column;align-items:flex-end;gap:10rpx}.hero-status-actions .hero-sync-button{min-width:88rpx;width:88rpx;padding:0;border-radius:22rpx}.hero-status-actions .hero-sync-button image{width:32rpx;height:32rpx}.hero-meta{min-height:0;margin-top:12rpx}.hero-meta small{display:block}
/* Demo-friendly session control: the login page is reachable without clearing browser storage manually. */
.hero-account-actions{display:flex;align-items:center;gap:10rpx}
/* 与下方设备配网/刷新按钮严格对齐：账号=设备配网(184×88)，退出=刷新(88×88) */
.hero-logout{display:flex;align-items:center;justify-content:center;margin:0;padding:0;border:1rpx solid rgba(255,255,255,.3);border-radius:20rpx;color:#fff;background:rgba(255,255,255,.16);font-size:23rpx;font-weight:650;line-height:1}
.hero-logout:first-child{min-width:184rpx;width:184rpx;min-height:88rpx;height:88rpx;border-radius:22rpx}
.hero-logout:last-child{min-width:88rpx;width:88rpx;min-height:88rpx;height:88rpx}
.hero-logout::after{border:0}
.hero-logout--pressed{background:rgba(255,255,255,.24);transform:scale(.97)}.sync{display:flex;align-items:center;gap:8rpx}.sync>text:last-child{color:#b9c7d8;font-size:19rpx}.situation-footer>view>view,.chart-title>view>view{display:flex;align-items:center;gap:7rpx}.chart-title>view>view>text:last-child{color:#667085;font-size:17rpx}
.mission-card,.ai-card{margin-top:18rpx;padding:22rpx}.mission-head,.ai-head{display:flex;align-items:flex-start;justify-content:space-between;gap:16rpx}.mission-head>view,.ai-head>view{display:flex;flex-direction:column;gap:5rpx}.eyebrow{color:#2457e6;font-size:16rpx;font-weight:750;letter-spacing:2rpx}.mission-head strong,.ai-head strong{font-size:26rpx}.mission-time{color:#8a94a6;font-size:17rpx}.mission-scenario{display:block;margin-top:16rpx;color:#344054;font-size:21rpx;line-height:1.5}.target-chips{display:flex;gap:8rpx;margin-top:14rpx}.target-chips text{padding:7rpx 13rpx;border-radius:99rpx;color:#2457e6;background:#eaf0ff;font-size:17rpx}.mission-constraint{display:block;margin-top:12rpx;color:#8a94a6;font-size:18rpx}.ai-card{border:1rpx solid #dce6ff;background:linear-gradient(145deg,#fff,#f5f8ff)}.ai-head image{width:40rpx;height:40rpx;padding:7rpx;border-radius:14rpx;background:#eaf0ff}.ai-summary,.ai-placeholder{display:block;margin-top:15rpx;color:#344054;font-size:21rpx;line-height:1.55}.ai-placeholder{color:#8a94a6}.ai-actions{display:grid;grid-template-columns:1fr 1fr;gap:10rpx;margin-top:16rpx}.ai-actions button{min-height:66rpx;padding:0 8rpx;font-size:19rpx}.ai-actions .primary-button{margin:0}.ai-actions .secondary-button{margin:0}
.weather-metrics{display:grid;grid-template-columns:repeat(4,1fr);gap:8rpx;margin-top:17rpx;padding:14rpx 0;border-top:1rpx solid rgba(147,174,198,.25);border-bottom:1rpx solid rgba(147,174,198,.25)}.weather-metrics view{display:flex;min-width:0;align-items:center;flex-direction:column;gap:4rpx;border-left:1rpx solid rgba(147,174,198,.2)}.weather-metrics view:first-child{border-left:0}.weather-metrics text{color:#667085;font-size:16rpx}.weather-metrics strong{color:#344054;font-size:20rpx}.weather-metrics small{margin-left:2rpx;color:#8a94a6;font-size:14rpx}.weather-alert{display:flex;align-items:center;gap:10rpx;margin-top:14rpx;padding:12rpx 13rpx;border:1rpx solid #f3c4a8;border-radius:15rpx;background:#fff4ec}.weather-alert image{width:28rpx;height:28rpx}.weather-alert view{display:flex;min-width:0;flex-direction:column;gap:3rpx}.weather-alert strong{color:#9a4a16;font-size:19rpx}.weather-alert text{overflow:hidden;color:#a36b4b;font-size:16rpx;text-overflow:ellipsis;white-space:nowrap}
.offline-banner{display:flex;align-items:center;gap:12rpx;margin-top:16rpx;padding:16rpx 16rpx;border:1rpx solid #f3c4a8;border-radius:18rpx;background:#fff4ec}.offline-banner image{width:34rpx;height:34rpx;flex:0 0 34rpx}.offline-banner text{color:#9a4a16;font-size:20rpx;line-height:1.5}.weather-hourly{margin-top:16rpx}.weather-subhead{display:flex;align-items:center;justify-content:space-between;margin-bottom:2rpx}.weather-subhead text:first-child{color:#344054;font-size:19rpx;font-weight:650}.weather-subhead text:last-child{color:#8a94a6;font-size:16rpx}.hourly-labels{display:flex;justify-content:space-between;margin-top:-9rpx}.hourly-labels text{color:#8a94a6;font-size:15rpx}.ai-badge{display:flex;align-items:center;gap:5rpx;padding:6rpx 9rpx;border-radius:99rpx;background:#eaf0ff}.ai-badge image{width:22rpx;height:22rpx;padding:0;background:transparent}.ai-badge text{color:#2457e6;font-size:15rpx}.ai-risk-row{display:flex;align-items:center;gap:8rpx;margin-top:13rpx;color:#667085;font-size:18rpx}.ai-risk{padding:5rpx 10rpx;border-radius:99rpx;color:#178c61;background:#eaf8f2;font-size:16rpx;font-weight:650}.ai-risk-high{color:#b54708;background:#ffe5d3}.ai-risk-medium{color:#9a5b0b;background:#fff2c7}.ai-recommendations{display:flex;flex-direction:column;gap:7rpx;margin-top:13rpx;padding:12rpx 13rpx;border-radius:15rpx;background:#f7f9fc}.ai-recommendations view{display:flex;align-items:flex-start;gap:8rpx}.ai-recommendations view text:last-child{color:#475467;font-size:18rpx;line-height:1.4}.recommend-dot{width:8rpx;height:8rpx;flex:0 0 8rpx;margin-top:7rpx;border-radius:50%;background:#2457e6}.ai-disclaimer{display:block;margin-top:10rpx;color:#98a2b3;font-size:15rpx}
.weather-head-actions{display:flex;align-items:center;gap:8rpx}.weather-refresh{display:flex;width:52rpx;height:52rpx;align-items:center;justify-content:center;padding:0;border:1rpx solid #dce6ef;border-radius:15rpx;background:rgba(255,255,255,.72)}.weather-refresh::after{border:0}.weather-refresh image{width:25rpx;height:25rpx}.weather-refresh[disabled]{opacity:.55}

</style>
