<script setup>
import { computed, onMounted, ref } from 'vue'
import { useRescue } from '../composables/useRescue.js'
import AiActionButton from './AiActionButton.vue'
import { overviewIcon, onlineIcon, eventsIcon, devicesIcon, cameraIcon, mapIcon, heartbeatIcon, personnelIcon } from '../assets/icons/rescue/index.js'

const { view, deviceRows, events, openEvents, sosEvents, detectionEvents, activeGeofences, recentAlerts, message, missionContext, formatTimeShort, lastRefreshedAt } = useRescue()
const onlineCount = computed(() => deviceRows.value.filter(item => item.online).length)
const freshPercent = computed(() => deviceRows.value.length ? Math.round(deviceRows.value.filter(item => !item.stale).length / deviceRows.value.length * 100) : 0)
const delayedCount = computed(() => deviceRows.value.filter(item => item.online && item.stale).length)
const networkOk = computed(() => message.value.startsWith('已连接'))
const missionLabel = computed(() => missionContext.value?.missionType || '待命巡检')
const trendDays = computed(() => {
  const now = new Date()
  const days = Array.from({ length: 7 }, (_, i) => {
    const date = new Date(now); date.setHours(0, 0, 0, 0); date.setDate(date.getDate() - (6 - i))
    return { key: date.toDateString(), label: `${date.getMonth() + 1}/${date.getDate()}`, value: 0 }
  })
  const map = new Map(days.map(day => [day.key, day]))
  events.value.forEach(event => {
    const date = new Date(event.occurredAt)
    if (Number.isNaN(date.getTime())) return
    const day = map.get(new Date(date.getFullYear(), date.getMonth(), date.getDate()).toDateString())
    if (day) day.value += 1
  })
  return days
})
const trendMax = computed(() => Math.max(...trendDays.value.map(day => day.value), 1))
const trendCoords = computed(() => trendDays.value.map((day, i) => ({ ...day, x: 22 + i * 46, y: 76 - (day.value / trendMax.value) * 52 })))
const trendPoints = computed(() => trendCoords.value.map(point => `${point.x},${point.y}`).join(' '))
</script>

<template>
  <div class="view overview overview-home">
    <header class="topbar home-header">
      <div class="home-title"><div class="home-mark"><img :src="overviewIcon" alt=""></div><div><p>JUHANG RESCUE · OPERATIONS</p><h2>救援指挥中心</h2><span>设备、任务与告警的统一入口</span></div></div>
      <div class="home-actions"><span class="home-link-state"><i :class="networkOk ? 'is-ok' : 'is-warn'"></i>{{ networkOk ? '指挥链路正常' : '等待后台同步' }}</span><AiActionButton kind="OVERVIEW" label="AI态势摘要"/><button type="button" class="screen-entry" @click="view = 'screen'"><img :src="mapIcon" alt="">进入救援大屏</button></div>
    </header>

    <main class="home-content">
      <section class="home-hero">
        <div><small>COMMAND OVERVIEW</small><h1>今天的救援态势，<em>一眼掌握</em></h1><p>地图与三维态势已独立到“救援大屏”，首页专注于快速确认设备、任务和告警状态。</p></div>
        <button type="button" class="hero-screen-button" @click="view = 'screen'"><img :src="mapIcon" alt=""><div class="hero-screen-text"><span>打开 3D 救援大屏</span><small>查看地图、轨迹与围栏</small></div><b>→</b></button>
      </section>

      <section class="home-kpis" aria-label="运行指标">
        <article class="home-kpi"><div class="kpi-icon kpi-icon--blue"><img :src="onlineIcon" alt=""></div><div><small>心跳在线设备</small><b>{{ onlineCount }}<span>/ {{ deviceRows.length }}</span></b><em>{{ delayedCount ? `${delayedCount} 台数据滞后` : '数据更新正常' }}</em></div></article>
        <article class="home-kpi"><div class="kpi-icon kpi-icon--red"><img :src="eventsIcon" alt=""></div><div><small>待处置事件</small><b>{{ openEvents.length }}</b><em :class="{ danger: openEvents.length }">{{ openEvents.length ? '需要现场确认' : '当前无待办' }}</em></div></article>
        <article class="home-kpi"><div class="kpi-icon kpi-icon--green"><img :src="heartbeatIcon" alt=""></div><div><small>救援链路</small><b>{{ networkOk ? '正常' : '检查中' }}</b><em>{{ lastRefreshedAt ? `最近同步 ${formatTimeShort(lastRefreshedAt)}` : '等待首次同步' }}</em></div></article>
        <article class="home-kpi"><div class="kpi-icon kpi-icon--violet"><img :src="cameraIcon" alt=""></div><div><small>识别记录</small><b>{{ detectionEvents.length }}</b><em>来自现场影像</em></div></article>
      </section>

      <section class="home-grid">
        <article class="home-card home-card--task"><header><div><small>ACTIVE MISSION</small><h3><img :src="personnelIcon" alt="">当前任务</h3></div><span class="status-chip">{{ missionLabel }}</span></header><div class="task-body"><strong>{{ missionContext?.scenario || '尚未设置任务场景' }}</strong><p>{{ missionContext?.constraints || '可从任务管理中设置任务情景、约束和识别目标。' }}</p><button type="button" @click="view = 'mission'">打开任务管理 <b>→</b></button></div></article>
        <article class="home-card"><header><div><small>FIELD DEVICES</small><h3><img :src="devicesIcon" alt="">现场设备</h3></div><button type="button" class="text-action" @click="view = 'devices'">设备管理 ›</button></header><div v-if="deviceRows.length" class="home-device-list"><div v-for="device in deviceRows.slice(0, 4)" :key="device.deviceId"><i :class="device.online ? 'is-ok' : 'is-off'"></i><span><b>{{ device.displayId }}</b><small>{{ device.dataState }}</small></span><em>{{ device.online ? '在线' : '离线' }}</em></div></div><p v-else class="home-empty">暂无设备上报</p></article>
        <article class="home-card"><header><div><small>RECENT ALERTS</small><h3><img :src="eventsIcon" alt="">最新告警</h3></div><button type="button" class="text-action" @click="view = 'events'">事件处置 ›</button></header><div class="home-alert-list"><div v-for="(alert, index) in recentAlerts.slice(0, 4)" :key="index" :class="['home-alert', alert.severity]"><i></i><span><b>{{ alert.text }}</b><small>{{ formatTimeShort(alert.time) }}</small></span></div><p v-if="!recentAlerts.length" class="home-empty">暂无最新告警</p></div></article>
      </section>

      <section class="home-insights" aria-label="态势趋势预览">
        <article class="home-chart-card">
          <header><div><small>INCIDENT PULSE</small><h3><img :src="eventsIcon" alt="">近 7 日事件趋势</h3></div><span class="chart-badge">实时事件</span></header>
          <svg class="home-trend-svg" viewBox="0 0 320 108" role="img" :aria-label="`近 7 日事件趋势，最高 ${trendMax} 项`">
            <line x1="22" y1="76" x2="298" y2="76" class="trend-axis"/><line x1="22" y1="50" x2="298" y2="50" class="trend-gridline"/><line x1="22" y1="24" x2="298" y2="24" class="trend-gridline"/>
            <polyline :points="trendPoints" class="trend-line"/>
            <g v-for="point in trendCoords" :key="point.key"><circle :cx="point.x" :cy="point.y" r="3.5" class="trend-dot"/><text :x="point.x" y="97" class="trend-label" text-anchor="middle">{{ point.label }}</text></g>
          </svg>
          <p class="chart-note">按事件发生时间统计，点击事件处置查看详情。</p>
        </article>
        <article class="home-chart-card home-signal-card">
          <header><div><small>LINK QUALITY</small><h3><img :src="heartbeatIcon" alt="">救援链路质量</h3></div><span class="chart-badge">轻量指标</span></header>
          <div class="signal-meter"><div><span>设备在线率</span><b>{{ deviceRows.length ? Math.round(onlineCount / deviceRows.length * 100) : 0 }}%</b></div><i><em :style="{ width: `${deviceRows.length ? Math.round(onlineCount / deviceRows.length * 100) : 0}%` }"></em></i></div>
          <div class="signal-meter"><div><span>数据新鲜度</span><b>{{ deviceRows.length ? `${freshPercent}%` : '暂无遥测' }}</b></div><i><em :class="{ warning: delayedCount }" :style="{ width: `${freshPercent}%` }"></em></i></div>
          <div class="signal-meter"><div><span>通信状态</span><b>{{ networkOk ? '正常' : '等待同步' }}</b></div><i><em :class="{ warning: !networkOk }" :style="{ width: networkOk ? '100%' : '0%' }"></em></i></div>
          <p class="chart-note">在线率按心跳，新鲜度按遥测；通信条只表示后台连接状态，不是链路质量评分。</p>
        </article>
      </section>

      <section class="home-footer-row"><div class="home-footer-note"><img :src="mapIcon" alt=""><div><b>地图、轨迹和电子围栏已集中到救援大屏</b><span>进入大屏后可查看 3D 地图、设备位置、事件点和活动围栏。</span></div><button type="button" @click="view = 'screen'">立即查看</button></div><div class="home-mini-status"><span><img :src="devicesIcon" alt="">设备 {{ deviceRows.length }}</span><span><img :src="eventsIcon" alt="">SOS {{ sosEvents.length }}</span><span><img :src="mapIcon" alt="">围栏 {{ activeGeofences.length }}</span></div></section>
    </main>
  </div>
</template>

<style scoped>
.overview-home{height:100vh;min-height:0;background:#f5f8fd;color:#1d2c49}.home-header{min-height:78px;padding:13px 24px;background:#fff;border-bottom:1px solid #e5ebf4}.home-title{display:flex;align-items:center;gap:11px}.home-mark{width:38px;height:38px;display:grid;place-items:center;border:1px solid #cfe0fb;border-radius:11px;background:#eef4ff}.home-mark img{width:23px;height:23px}.home-title p{margin:0 0 3px;color:#7790b6;font:600 9px/1.2 ui-monospace,"Cascadia Mono",monospace;letter-spacing:.14em}.home-title h2{margin:0;color:#1d2c49;font-size:20px;letter-spacing:.04em}.home-title span{display:block;margin-top:3px;color:#8a98ac;font-size:10px}.home-actions{display:flex;align-items:center;gap:13px}.home-link-state{color:#65758d;font-size:11px}.home-link-state i{display:inline-block;width:7px;height:7px;margin-right:6px;border-radius:50%;background:#a9b5c7}.home-link-state i.is-ok{background:#43b98f;box-shadow:0 0 0 4px rgba(67,185,143,.12)}.home-link-state i.is-warn{background:#f0ad47}.screen-entry,.hero-screen-button,.home-footer-note button{display:inline-flex;align-items:center;gap:7px;border:0;border-radius:9px;background:#3f74f6;color:#fff;cursor:pointer}.screen-entry{padding:9px 12px;font-size:11px}.screen-entry img{width:15px;height:15px;filter:brightness(2)}.home-content{min-height:0;overflow:auto;padding:22px 24px 30px}.home-hero{display:flex;justify-content:space-between;align-items:center;gap:18px;padding:24px 26px;border:1px solid #d8e4f3;border-radius:16px;background:linear-gradient(120deg,#eef5ff,#fff);box-shadow:0 10px 30px rgba(47,78,123,.07)}.home-hero small,.home-card header small{color:#7790b6;font:600 9px/1.2 ui-monospace,"Cascadia Mono",monospace;letter-spacing:.13em}.home-hero h1{margin:7px 0 5px;color:#1d2c49;font-size:25px;letter-spacing:.03em}.home-hero h1 em{color:#3f74f6;font-style:normal}.home-hero p{margin:0;color:#7d8ca5;font-size:12px}.hero-screen-button{position:relative;min-width:210px;padding:13px 38px 13px 14px;text-align:left;background:linear-gradient(145deg,#477df5,#3a64d9);box-shadow:0 8px 18px rgba(63,116,246,.2)}.hero-screen-button img{width:20px;height:20px;filter:brightness(2)}.hero-screen-button span{font-size:12px}.hero-screen-button small{position:absolute;left:49px;bottom:8px;color:#dce7ff;font-size:9px}.hero-screen-button b{position:absolute;right:13px;top:18px;font-size:20px;font-weight:400}.home-kpis{display:grid;grid-template-columns:repeat(4,minmax(0,1fr));gap:12px;margin-top:15px}.home-kpi{display:flex;align-items:center;gap:11px;padding:15px;border:1px solid #e1eaf6;border-radius:13px;background:#fff;box-shadow:0 7px 20px rgba(42,70,112,.05)}.kpi-icon{width:38px;height:38px;display:grid;place-items:center;border-radius:11px}.kpi-icon img{width:20px;height:20px}.kpi-icon--blue{background:#edf3ff}.kpi-icon--red{background:#fff0f2}.kpi-icon--green{background:#ebfaf4}.kpi-icon--violet{background:#f3efff}.home-kpi>div:last-child{display:grid;gap:3px;min-width:0}.home-kpi small{color:#7d8ca5;font-size:10px}.home-kpi b{color:#1d2c49;font:700 20px/1 "Cascadia Mono",monospace}.home-kpi b span{color:#9aa8bb;font-size:12px}.home-kpi em{overflow:hidden;text-overflow:ellipsis;white-space:nowrap;color:#8b98ac;font-size:9px;font-style:normal}.home-kpi em.danger{color:#e75e72}.home-grid{display:grid;grid-template-columns:1.15fr 1fr 1fr;gap:12px;margin-top:15px}.home-card{min-width:0;padding:16px;border:1px solid #e1eaf6;border-radius:14px;background:#fff;box-shadow:0 7px 22px rgba(42,70,112,.055)}.home-card header{display:flex;align-items:flex-start;justify-content:space-between;gap:10px}.home-card h3{display:flex;align-items:center;gap:6px;margin:4px 0 0;color:#1d2c49;font-size:14px}.home-card h3 img{width:17px;height:17px}.status-chip{padding:4px 8px;border-radius:999px;background:#edf3ff;color:#3f74f6;font-size:10px}.task-body{display:grid;gap:8px;margin-top:20px}.task-body strong{color:#263856;font-size:16px}.task-body p{min-height:34px;margin:0;color:#7d8ca5;font-size:11px;line-height:1.55}.task-body button,.text-action{border:0;background:transparent;color:#3f74f6;cursor:pointer;font-size:10px;text-align:left}.task-body button b{margin-left:5px;font-size:16px;font-weight:400}.home-device-list,.home-alert-list{display:grid;gap:4px;margin-top:16px}.home-device-list>div{display:grid;grid-template-columns:8px minmax(0,1fr) auto;align-items:center;gap:8px;padding:8px;border-radius:8px;background:#f8faff}.home-device-list span,.home-alert span{display:grid;gap:2px;min-width:0}.home-device-list b,.home-alert b{overflow:hidden;text-overflow:ellipsis;white-space:nowrap;color:#334765;font-size:11px}.home-device-list small,.home-alert small{overflow:hidden;text-overflow:ellipsis;white-space:nowrap;color:#8b98ac;font-size:9px}.home-device-list em{color:#43b98f;font-size:9px;font-style:normal}.home-device-list i,.home-alert i{width:7px;height:7px;border-radius:50%;background:#a9b5c7}.home-device-list i.is-ok{background:#43b98f}.home-device-list i.is-off{background:#e75e72}.home-alert{display:grid;grid-template-columns:7px minmax(0,1fr);gap:8px;padding:8px;border-radius:8px;background:#f8faff}.home-alert i{background:#f0ad47}.home-alert.danger i{background:#e75e72}.home-empty{padding:18px 0;margin:0;color:#8b98ac;text-align:center;font-size:11px}.home-footer-row{display:grid;grid-template-columns:minmax(0,1fr) auto;align-items:center;gap:12px;margin-top:15px}.home-footer-note{display:flex;align-items:center;gap:10px;padding:13px 15px;border:1px solid #d5e3f4;border-radius:12px;background:#eef5ff}.home-footer-note>img{width:20px;height:20px}.home-footer-note>div{display:grid;gap:3px;min-width:0}.home-footer-note b{color:#2d4b75;font-size:11px}.home-footer-note span{color:#7086a4;font-size:10px}.home-footer-note button{margin-left:auto;padding:8px 11px;flex-shrink:0;font-size:10px}.home-mini-status{display:flex;gap:11px;padding:10px 12px;border:1px solid #e1eaf6;border-radius:11px;background:#fff;color:#72839d;font-size:10px}.home-mini-status span{display:flex;align-items:center;gap:4px;white-space:nowrap}.home-mini-status img{width:13px;height:13px}
@media(max-width:1120px){.home-kpis{grid-template-columns:repeat(2,1fr)}.home-grid{grid-template-columns:1fr 1fr}.home-card--task{grid-column:1/-1}.command-header{grid-template-columns:1fr auto}}
@media(max-width:720px){.home-header{padding:11px 14px}.home-title h2{font-size:17px}.home-title span{display:none}.home-actions{gap:7px}.home-link-state{display:none}.screen-entry{padding:8px;font-size:10px}.home-content{padding:14px}.home-hero{align-items:flex-start;flex-direction:column;padding:19px}.home-hero h1{font-size:21px}.hero-screen-button{width:100%}.home-kpis,.home-grid{grid-template-columns:1fr}.home-card--task{grid-column:auto}.home-footer-row{grid-template-columns:1fr}.home-mini-status{justify-content:space-around}.home-footer-note{align-items:flex-start;flex-wrap:wrap}.home-footer-note button{margin-left:30px}}
/* 参考图同源的浅色玻璃层：青蓝主色，橙黄仅用于告警，不引入紫粉杂色 */
.overview-home{background:radial-gradient(circle at 12% 14%,rgba(77,210,255,.3),transparent 30%),radial-gradient(circle at 86% 12%,rgba(133,207,255,.22),transparent 28%),linear-gradient(135deg,#eaf8ff 0%,#dff3ff 52%,#f5fbff 100%)}
.home-header{background:rgba(255,255,255,.72);border-bottom-color:rgba(184,221,245,.74);backdrop-filter:blur(18px) saturate(135%)}
.home-content{position:relative;isolation:isolate;padding-top:24px}.home-content::before,.home-content::after{content:"";position:absolute;z-index:-1;border-radius:50%;pointer-events:none}.home-content::before{width:420px;height:420px;top:-150px;right:-120px;background:radial-gradient(circle,rgba(71,211,255,.24),rgba(71,211,255,0) 68%)}.home-content::after{width:560px;height:300px;bottom:-140px;left:18%;background:radial-gradient(ellipse,rgba(255,201,87,.16),rgba(255,201,87,0) 70%)}
.home-hero{border-color:rgba(255,255,255,.88);background:linear-gradient(120deg,rgba(255,255,255,.82),rgba(230,247,255,.64));box-shadow:0 16px 38px rgba(37,117,170,.1),inset 0 1px 0 rgba(255,255,255,.8);backdrop-filter:blur(16px) saturate(135%)}
.home-hero h1 em{color:#1677ff}.hero-screen-button{background:linear-gradient(145deg,#16bfea,#1677ff);box-shadow:0 10px 22px rgba(22,119,255,.24)}
.home-kpi,.home-card{border-color:rgba(255,255,255,.86);background:rgba(255,255,255,.68);box-shadow:0 12px 28px rgba(37,117,170,.08),inset 0 1px 0 rgba(255,255,255,.72);backdrop-filter:blur(14px) saturate(130%)}
.home-footer-note,.home-mini-status{border-color:rgba(255,255,255,.84);background:rgba(230,247,255,.68);box-shadow:0 10px 24px rgba(37,117,170,.07);backdrop-filter:blur(12px)}
.home-insights{display:grid;grid-template-columns:1.2fr 1fr;gap:12px;margin-top:15px}.home-chart-card{min-width:0;padding:16px;border:1px solid rgba(255,255,255,.86);border-radius:14px;background:rgba(255,255,255,.68);box-shadow:0 12px 28px rgba(37,117,170,.08),inset 0 1px 0 rgba(255,255,255,.72);backdrop-filter:blur(14px) saturate(130%)}.home-chart-card header{display:flex;align-items:flex-start;justify-content:space-between;gap:10px}.home-chart-card header small{color:#7790b6;font:600 9px/1.2 ui-monospace,"Cascadia Mono",monospace;letter-spacing:.13em}.home-chart-card h3{display:flex;align-items:center;gap:6px;margin:4px 0 0;color:#1d2c49;font-size:14px}.home-chart-card h3 img{width:17px;height:17px}.chart-badge{padding:4px 8px;border-radius:999px;background:#edf3ff;color:#3f74f6;font-size:9px;white-space:nowrap}.chart-badge.demo{background:#fff4e6;color:#bd7a2b}.home-trend-svg{display:block;width:100%;height:128px;margin-top:8px}.trend-axis{stroke:#cbdced;stroke-width:1}.trend-gridline{stroke:#e3edf6;stroke-dasharray:3 4}.trend-line{fill:none;stroke:#3f74f6;stroke-width:3;stroke-linecap:round;stroke-linejoin:round}.trend-dot{fill:#fff;stroke:#3f74f6;stroke-width:2}.trend-label{fill:#8b98ac;font-size:9px}.chart-note{margin:0;color:#8b98ac;font-size:10px;line-height:1.5}.signal-meter{display:grid;gap:6px;margin-top:13px}.signal-meter>div{display:flex;justify-content:space-between;gap:12px;color:#65758d;font-size:11px}.signal-meter b{color:#315f8c;font:700 12px "Cascadia Mono",monospace}.signal-meter>i{display:block;height:7px;border-radius:999px;background:#edf3f8;overflow:hidden}.signal-meter em{display:block;height:100%;border-radius:inherit;background:linear-gradient(90deg,#57d7d2,#3f74f6);transition:width .25s ease}.signal-meter em.warning{background:linear-gradient(90deg,#ffd279,#ef9e67)}
.overview-home{height:100%;min-width:0;overflow-x:hidden}.home-header,.home-title{min-width:0}.home-actions{min-width:0;flex-wrap:wrap}.home-content{width:100%;box-sizing:border-box;overflow-x:hidden;overflow-y:auto}
@media(max-width:720px){.home-kpis,.home-grid,.home-insights{grid-template-columns:1fr}}
.hero-screen-button{flex-direction:row;align-items:center;gap:10px;min-width:236px;box-sizing:border-box;padding:13px 42px 13px 14px}
.hero-screen-button img{width:22px;height:22px;flex:none;filter:brightness(2)}
.hero-screen-button .hero-screen-text{flex:1;min-width:0;display:flex;flex-direction:column;align-items:flex-start;gap:3px}
.hero-screen-button span{display:block;font-size:14px;font-weight:600;line-height:1.25;white-space:nowrap}
.hero-screen-button small{display:block;position:static;left:auto;bottom:auto;font-size:11px;line-height:1.25;color:rgba(255,255,255,.88);white-space:nowrap;overflow:hidden;text-overflow:ellipsis}
.hero-screen-button b{position:static;right:auto;top:auto;margin-left:auto;font-size:16px;font-weight:700;line-height:1}
.home-hero > div:first-child{flex:1;min-width:0}
.hero-screen-button{flex:0 0 auto;min-width:auto;gap:10px;padding:13px 42px 13px 14px}
.hero-screen-button .hero-screen-text{gap:4px}
.hero-screen-button span{line-height:1.3}
.hero-screen-button small{line-height:1.3}
.overview-home{height:100%;min-height:0;overflow:hidden}
.home-content{flex:1;min-height:0;overflow-x:hidden;overflow-y:auto}
.home-footer-row{display:flex;align-items:center;gap:18px;margin-top:18px;padding:10px 14px;border:1px solid rgba(255,255,255,.84);border-radius:15px;background:rgba(230,247,255,.68);box-shadow:0 10px 24px rgba(37,117,170,.07),inset 0 1px 0 rgba(255,255,255,.75);backdrop-filter:blur(12px)}
.home-footer-note{flex:1;min-width:0;padding:4px 0;border:0;background:transparent;box-shadow:none}.home-footer-note span{overflow:hidden;text-overflow:ellipsis;white-space:nowrap}
.home-mini-status{align-self:stretch;justify-content:center;min-width:max-content;padding:5px 0 5px 18px;border:0;border-left:1px solid rgba(155,202,229,.58);border-radius:0;background:transparent;box-shadow:none}
@media(max-width:720px){.home-footer-row{display:grid;grid-template-columns:1fr;gap:10px;padding:12px 14px}.home-mini-status{justify-content:space-around;min-width:0;padding:10px 0 0;border-top:1px solid rgba(155,202,229,.58);border-left:0}.home-footer-note span{white-space:normal}}

/* ===== 宽屏演示密度：首屏优先，避免截图时必须滚动 ===== */
@media (min-width:900px) and (max-height:1400px){
  .home-content::before,.home-content::after{display:none}
  .home-header{min-height:52px;padding:6px 16px}
  .home-mark{width:32px;height:32px;border-radius:9px}
  .home-mark img{width:19px;height:19px}
  .home-title{gap:9px}
  .home-title p{font-size:7px;margin-bottom:1px}
  .home-title h2{font-size:16px;line-height:1.15}
  .home-title span{margin-top:1px;font-size:8px;line-height:1.15}
  .home-actions{gap:9px}
  .home-link-state{font-size:9px}
  .screen-entry{min-height:34px;padding:6px 9px;font-size:9px}
  .screen-entry img{width:14px;height:14px}
  .home-content{padding:8px 16px 8px}
  .home-hero{gap:12px;padding:10px 16px;border-radius:12px}
  .home-hero small{font-size:7px}
  .home-hero h1{margin:3px 0 2px;font-size:19px;line-height:1.25}
  .home-hero p{font-size:9px;line-height:1.3}
  .hero-screen-button{min-height:44px;padding:7px 30px 7px 10px}
  .hero-screen-button img{width:17px;height:17px}
  .hero-screen-button span{font-size:10px}
  .hero-screen-button small{font-size:8px}
  .hero-screen-button b{font-size:14px}
  .home-kpis{gap:7px;margin-top:7px}
  .home-kpi{gap:7px;padding:7px;border-radius:9px}
  .kpi-icon{width:26px;height:26px;border-radius:8px}
  .kpi-icon img{width:15px;height:15px}
  .home-kpi>div:last-child{gap:2px}
  .home-kpi small{font-size:8px}
  .home-kpi b{font-size:15px}
  .home-kpi b span{font-size:9px}
  .home-kpi em{font-size:7px}
  .home-grid,.home-insights{gap:7px;margin-top:7px}
  .home-card,.home-chart-card{padding:9px;border-radius:10px}
  .home-card h3,.home-chart-card h3{font-size:12px}
  .home-card h3 img,.home-chart-card h3 img{width:14px;height:14px}
  .home-card header small,.home-chart-card header small{font-size:7px}
  .status-chip,.chart-badge{padding:2px 6px;font-size:7px}
  .task-body{gap:4px;margin-top:8px}
  .task-body strong{font-size:13px}
  .task-body p{min-height:22px;font-size:9px;line-height:1.35}
  .task-body button,.text-action{font-size:8px}
  .home-device-list,.home-alert-list{gap:2px;margin-top:7px}
  .home-device-list>div,.home-alert{padding:4px 5px;gap:6px}
  .home-device-list b,.home-alert b{font-size:9px}
  .home-device-list small,.home-alert small,.home-device-list em{font-size:7px}
  .home-chart-card header{gap:6px}
  .home-trend-svg{height:62px;margin-top:3px}
  .chart-note{font-size:8px;line-height:1.3}
  .signal-meter{gap:3px;margin-top:4px}
  .signal-meter>div{font-size:8px}
  .signal-meter b{font-size:9px}
  .signal-meter>i{height:5px}
  .home-footer-row{gap:8px;margin-top:7px;padding:5px 8px;border-radius:10px}
  .home-footer-note{gap:8px}
  .home-footer-note>img{width:16px;height:16px}
  .home-footer-note b{font-size:9px}
  .home-footer-note span{font-size:8px}
  .home-footer-note button{padding:5px 8px;font-size:8px}
  .home-mini-status{padding-left:10px;font-size:8px}
}

/* 宽屏高视口回到可读的中等密度：不让页面变成缩略图 */
@media (min-width:1200px) and (min-height:800px) and (max-height:1400px){
  .home-header{min-height:70px;padding:12px 24px}
  .home-mark{width:38px;height:38px;border-radius:11px}
  .home-mark img{width:23px;height:23px}
  .home-title{gap:11px}
  .home-title p{font-size:9px;margin-bottom:3px}
  .home-title h2{font-size:20px;line-height:1.3}
  .home-title span{margin-top:3px;font-size:10px;line-height:1.3}
  .home-actions{gap:13px}
  .home-link-state{font-size:11px}
  .screen-entry{min-height:40px;padding:9px 12px;font-size:11px}
  .home-content{padding:18px 24px 22px}
  .home-hero{gap:18px;padding:20px 24px;border-radius:15px}
  .home-hero small{font-size:9px}
  .home-hero h1{margin:6px 0 4px;font-size:25px;line-height:1.35}
  .home-hero p{font-size:12px;line-height:1.5}
  .hero-screen-button{min-height:54px;padding:11px 36px 11px 14px}
  .hero-screen-button img{width:20px;height:20px}
  .hero-screen-button span{font-size:12px}
  .hero-screen-button small{font-size:9px}
  .hero-screen-button b{font-size:16px}
  .home-kpis{gap:11px;margin-top:13px}
  .home-kpi{gap:10px;padding:12px;border-radius:12px}
  .kpi-icon{width:35px;height:35px;border-radius:10px}
  .kpi-icon img{width:19px;height:19px}
  .home-kpi small{font-size:10px}
  .home-kpi b{font-size:19px}
  .home-kpi b span{font-size:11px}
  .home-kpi em{font-size:8px}
  .home-grid,.home-insights{gap:11px;margin-top:13px}
  .home-card,.home-chart-card{padding:14px;border-radius:13px}
  .home-card h3,.home-chart-card h3{font-size:14px}
  .home-card h3 img,.home-chart-card h3 img{width:16px;height:16px}
  .home-card header small,.home-chart-card header small{font-size:9px}
  .status-chip,.chart-badge{padding:3px 8px;font-size:9px}
  .task-body{gap:7px;margin-top:15px}
  .task-body strong{font-size:16px}
  .task-body p{min-height:30px;font-size:11px;line-height:1.5}
  .task-body button,.text-action{font-size:10px}
  .home-device-list,.home-alert-list{gap:3px;margin-top:12px}
  .home-device-list>div,.home-alert{padding:7px;gap:7px}
  .home-device-list b,.home-alert b{font-size:11px}
  .home-device-list small,.home-alert small,.home-device-list em{font-size:9px}
  .home-trend-svg{height:108px;margin-top:6px}
  .chart-note{font-size:9px;line-height:1.5}
  .signal-meter{gap:5px;margin-top:10px}
  .signal-meter>div{font-size:10px}
  .signal-meter b{font-size:11px}
  .signal-meter>i{height:6px}
  .home-footer-row{gap:12px;margin-top:13px;padding:8px 12px;border-radius:12px}
  .home-footer-note>img{width:19px;height:19px}
  .home-footer-note b{font-size:10px}
  .home-footer-note span{font-size:9px}
  .home-footer-note button{padding:7px 10px;font-size:9px}
  .home-mini-status{padding-left:14px;font-size:9px}
}
/* 短屏只收紧间距，不把业务文字压成 7px。 */
@media(min-width:1200px) and (max-height:799px){
 .home-header{min-height:58px}.home-title h2{font-size:18px}.home-title p,.home-title span{font-size:9px}
 .home-content{padding:10px 16px}.home-hero{padding:14px 16px}.home-hero h1{font-size:22px}.home-hero p{font-size:11px}
 .home-kpi{padding:9px}.home-kpi small{font-size:11px}.home-kpi em{font-size:10px}.home-kpi b{font-size:19px}
 .home-card,.home-chart-card{padding:12px}.home-card h3,.home-chart-card h3{font-size:14px}
 .home-card header small,.home-chart-card header small{font-size:9px}
 .task-body strong{font-size:15px}.task-body p{font-size:11px}.task-body button,.text-action{font-size:11px}
 .home-device-list b,.home-alert b{font-size:12px}.home-device-list small,.home-alert small,.home-device-list em{font-size:10px}
 .home-device-list>div,.home-alert{padding:6px}.home-trend-svg{height:80px}
 .chart-note,.signal-meter>div{font-size:10px}.signal-meter b{font-size:11px}.signal-meter{margin-top:6px}
 .home-footer-note b{font-size:11px}.home-footer-note span,.home-mini-status,.home-footer-note button{font-size:10px}
}
</style>
