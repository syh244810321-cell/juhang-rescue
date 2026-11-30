<script setup>
// 指挥平台外壳：左侧导航 + 视图切换。
// 各视图逻辑集中在 composables/useRescue.js，模板拆到 components/ 各视图组件。
import { computed, nextTick, onMounted, onUnmounted, ref, watch } from 'vue'
import { useRescue } from './composables/useRescue.js'
import { useAuth, injectSessionToken } from './composables/useAuth.js'
import SideNav from './components/SideNav.vue'
import LoginView from './components/LoginView.vue'
import OverviewView from './components/OverviewView.vue'
import BigScreenView from './components/BigScreenView.vue'
import TaskView from './components/TaskView.vue'
import EventsView from './components/EventsView.vue'
import DevicesView from './components/DevicesView.vue'
import CameraView from './components/CameraView.vue'
import CommView from './components/CommView.vue'
import DigitalLifeAssistant from './components/DigitalLifeAssistant.vue'
import DataVizView from './components/DataVizView.vue'
import ComponentsView from './components/ComponentsView.vue'
import AiRecordsView from './components/AiRecordsView.vue'
import AccountManagementView from './components/AccountManagementView.vue'
import LiveKitCall from './components/LiveKitCall.vue'
import MeetingWorkspace from './components/MeetingWorkspace.vue'
import { useLiveKitCall } from './composables/useLiveKitCall.js'
import { useMeetingInvite, acceptInvite, rejectInvite } from './composables/useMeetingInvite.js'

const { view, commandMessage, criticalEvents, changeEventStatus, eventTypeLabel, formatTimeShort, init, dispose, selectedTrackDevice, loadTrack, deviceDisplayId } = useRescue()
const criticalAlertStorageKey = 'juhang.dismissed-critical-alert'
const dismissedCriticalAlertKey = ref(typeof window !== 'undefined' ? window.sessionStorage.getItem(criticalAlertStorageKey) || '' : '')
const criticalAlertKey = computed(() => criticalEvents.value[0]?.id || '')
const showCriticalAlert = computed(() => criticalEvents.value.length > 0 && criticalAlertKey.value !== dismissedCriticalAlertKey.value)
function dismissCriticalAlert() {
  dismissedCriticalAlertKey.value = criticalAlertKey.value
  if (dismissedCriticalAlertKey.value) window.sessionStorage.setItem(criticalAlertStorageKey, dismissedCriticalAlertKey.value)
}
const call = useLiveKitCall()
// 只有一个可识别且已连接的房间才显示右下角会议小窗，避免半初始化状态污染后台。
const callActive = computed(() => Boolean(call.active.value && call.connected.value && call.roomId.value.trim()))
const { isAuthenticated, authReady, restoreSession, logout } = useAuth()
const { invite, startInviteListener, stopInviteListener } = useMeetingInvite()
let toastTimer
// 首页用 v-show 常驻以保留地图实例，切回时不会重新挂载，需要手动重播滑入动画
const overviewEl = ref(null)
watch(view, (value) => {
  if (value !== 'overview') return
  nextTick(() => {
    const el = overviewEl.value
    if (!el) return
    el.style.animation = 'none'
    void el.offsetWidth
    el.style.animation = ''
  })
})
// App 端经 web-view 带 handoffCode 打开网页会议室时，免登录直接入会（/livekit/exchange 不校验会话）。
// 这样 App 与网页端才能真正进入同一 LiveKit 房间互通视频。
const handoff = ref(null)
function parseHandoff() {
  try {
    const p = new URLSearchParams(window.location.search)
    const code = p.get('handoffCode')
    if (!code) return null
    return {
      handoffCode: code,
      roomId: p.get('roomId') || '',
      participantName: p.get('participantName') || '参会者',
      callType: p.get('callType') || 'WEB_APP',
      maxParticipants: Number(p.get('maxParticipants') || 6),
      startWithMic: p.get('startWithMic') !== '0',
      startWithCamera: p.get('startWithCamera') === '1',
      apiBase: p.get('apiBase') || import.meta.env.VITE_API_BASE || `${window.location.origin}/api`,
      sessionToken: p.get('sessionToken') || null,
      username: p.get('username') || '参会者',
    }
  } catch {
    return null
  }
}
onMounted(async () => {
  await restoreSession()
  handoff.value = parseHandoff()
  if (handoff.value?.sessionToken) injectSessionToken(handoff.value.sessionToken, handoff.value.username)
  if (handoff.value && !call.active.value) {
    call.startCall({ ...handoff.value, clientType: 'web', sessionToken: null })
  }
  if (isAuthenticated.value) { init(); startInviteListener() }
})
watch(isAuthenticated, async (authenticated) => {
  if (authenticated) {
    await nextTick()
    init()
    startInviteListener()
  } else {
    dispose()
    stopInviteListener()
  }
}, { flush: 'post' })
watch(selectedTrackDevice, () => loadTrack())
watch(commandMessage, (value) => {
  clearTimeout(toastTimer)
  if (value) toastTimer = setTimeout(() => { commandMessage.value = '' }, 4500)
})
onUnmounted(() => { clearTimeout(toastTimer); dispose() })
</script>

<template>
  <main v-if="!authReady" class="auth-loading">正在验证登录状态…</main>
  <LoginView v-else-if="!isAuthenticated && !handoff" />
  <LiveKitCall v-else-if="handoff" mode="full" @close="handoff = null" />
  <main v-else class="app">
    <SideNav @logout="logout" />
    <section v-if="showCriticalAlert" class="critical-alert" role="alert" aria-live="assertive">
      <div>
        <b>紧急告警 · {{ criticalEvents.length }} 项待处置</b>
        <span>{{ eventTypeLabel(criticalEvents[0].type) }} · {{ deviceDisplayId(criticalEvents[0].deviceId) }} · {{ criticalEvents[0].summary || '请立即确认现场情况' }} · {{ formatTimeShort(criticalEvents[0].occurredAt) }}</span>
      </div>
      <div class="critical-alert-actions">
        <button v-if="criticalEvents[0].status === 'OPEN'" type="button" @click="changeEventStatus(criticalEvents[0].id, 'ACKNOWLEDGED')">立即确认</button>
        <button type="button" class="critical-alert-link" @click="view = 'events'">查看处置</button>
        <button type="button" class="critical-alert-dismiss" aria-label="关闭顶部紧急告警提示" title="关闭本次提示" @click="dismissCriticalAlert">×</button>
      </div>
    </section>
    <section class="workspace">
      <div v-show="view === 'overview'" ref="overviewEl" class="view-enter"><OverviewView /></div>
      <div v-if="view === 'screen'" class="view-enter"><BigScreenView /></div>
      <div v-if="view === 'mission'" class="view-enter"><TaskView /></div>
      <div v-if="view === 'events'" class="view-enter"><EventsView /></div>
      <div v-if="view === 'devices'" class="view-enter"><DevicesView /></div>
      <div v-if="view === 'camera'" class="view-enter"><CameraView /></div>
      <div v-if="view === 'comm'" class="view-enter"><CommView /></div>
      <div v-if="view === 'calls'" class="view-enter"><MeetingWorkspace /></div>
      <div v-show="view === 'dataviz'" class="view-enter"><DataVizView /></div>
      <div v-if="view === 'components'" class="view-enter"><ComponentsView /></div>
      <div v-if="view === 'ai-records'" class="view-enter"><AiRecordsView /></div>
      <div v-if="view === 'accounts'" class="view-enter"><AccountManagementView /></div>
    </section>
    <!-- 会议中且当前不在「音视频会议」栏目：右下角常驻小窗，可随时点开回归，不影响查看其它栏目 -->
    <LiveKitCall v-if="callActive && view !== 'calls'" mode="pip" @open="view = 'calls'" @close="view = 'calls'" />
    <div v-if="invite" class="invite-modal" role="dialog" aria-modal="true">
      <div class="invite-card">
        <div class="invite-icon">📞</div>
        <h3>收到会议邀请</h3>
        <p><b>{{ invite.host }}</b> 邀请你加入会议房间 <code>{{ invite.roomId }}</code></p>
        <p v-if="invite.error" class="invite-error">{{ invite.error }}</p>
        <div class="invite-actions">
          <button type="button" class="invite-reject" :disabled="invite.joining" @click="rejectInvite">拒绝</button>
          <button type="button" class="invite-accept" :disabled="invite.joining" @click="acceptInvite">
            {{ invite.joining ? '正在加入…' : '加入会议' }}
          </button>
        </div>
      </div>
    </div>
    <DigitalLifeAssistant />
  </main>
  <small v-if="commandMessage" class="toast">{{ commandMessage }}</small>
</template>

<style>
.app{display:flex;height:100vh;min-height:0;background:#071522;color:#e8f0f7;font-family:"Microsoft YaHei",sans-serif}
.auth-loading{min-height:100dvh;display:grid;place-items:center;background:#071522;color:#b8d4e2;font:14px "Microsoft YaHei",sans-serif}
.sidenav{width:200px;min-width:200px;background:#0c2134;border-right:1px solid #1e4058;display:flex;flex-direction:column;padding:16px 10px}
.brand{border-bottom:1px solid #1e4058;padding:0 8px 14px;margin-bottom:10px}
.brand b{color:#38d4ff;font-size:20px;display:block}
.brand span{font-size:11px;color:#8eb0c4}
.sidenav nav{display:flex;flex-direction:column;gap:4px}
.sidenav nav button{display:flex;align-items:center;gap:10px;padding:10px 12px;border:0;border-radius:7px;background:transparent;color:#b8c9d7;font-size:14px;cursor:pointer;text-align:left}
.sidenav nav button:hover{background:#102b3d}
.sidenav nav button.active{background:#1a5570;color:#fff}
.sidenav nav button i{font-style:normal;width:18px;text-align:center}
.nav-dot{margin-left:auto;background:#e63c4a;color:#fff;font-size:10px;border-radius:10px;padding:1px 7px}
.conn{margin-top:auto;padding:10px 8px;border-top:1px solid #1e4058;display:flex;align-items:center;gap:7px}
.conn small{color:#8eb0c4;font-size:11px;line-height:1.4}
.logout-btn{margin:10px 8px 0;padding:9px 10px;border:1px solid #28516b;border-radius:6px;background:transparent;color:#a8c6d4;font-size:12px;cursor:pointer;transition:background .18s ease,color .18s ease}.logout-short{display:none}
.logout-btn:hover{background:#16384d;color:#fff}.logout-btn:focus-visible{outline:3px solid #65d9ff;outline-offset:2px}
.dot-ok,.dot-bad{width:8px;height:8px;border-radius:50%;display:inline-block;flex-shrink:0}
.dot-ok{background:#62e5b7}.dot-bad{background:#ff7180}
.workspace{flex:1;min-width:0;display:flex;flex-direction:column;overflow:hidden}
/* 每个页面通过中间包装层占满工作区，内部 .view 才能获得可滚动的高度。 */
.workspace>div{flex:1;min-height:0;min-width:0;display:flex;flex-direction:column;overflow:hidden}
.critical-alert{position:fixed;z-index:120;top:12px;left:214px;right:16px;min-height:44px;display:flex;justify-content:space-between;align-items:center;gap:14px;padding:9px 12px;border:1px solid #ff7180;border-left:5px solid #ff4053;border-radius:8px;background:#521d29;color:#fff;box-shadow:0 10px 24px rgba(0,0,0,.28)}
.critical-alert>div:first-child{min-width:0;display:flex;gap:9px;align-items:baseline;flex-wrap:wrap}.critical-alert b{font-size:13px}.critical-alert span{font-size:12px;color:#ffe3e6;overflow:hidden;text-overflow:ellipsis;white-space:nowrap;max-width:780px}.critical-alert-actions{display:flex;gap:7px;flex-shrink:0}.critical-alert button{min-height:32px;padding:5px 10px;border:1px solid #fff;border-radius:5px;background:#fff;color:#8f1d2d;font-weight:700;cursor:pointer}.critical-alert .critical-alert-link{background:transparent;color:#fff}.critical-alert .critical-alert-dismiss{width:32px;padding:0;border-color:transparent;background:transparent;color:inherit;font-size:22px;font-weight:500;line-height:1}.critical-alert .critical-alert-dismiss:hover{background:rgba(255,255,255,.14)}.critical-alert button:focus-visible{outline:3px solid #65d9ff;outline-offset:2px}
.view{flex:1;display:flex;flex-direction:column;overflow-x:hidden;overflow-y:auto;min-width:0;width:100%;box-sizing:border-box}
.topbar{display:flex;justify-content:space-between;align-items:center;padding:14px 22px;background:#091a29;border-bottom:1px solid #1e4058;gap:12px}
.topbar h2{margin:0;font-size:17px;color:#54d8ff}
.topbar small{color:#91b7ca;font-size:12px}
.topbar-actions{display:flex;align-items:center;gap:10px}
.camera-state{color:#8ad4f2;font-size:12px}
.camera-select{max-width:220px;padding:6px;border:1px solid #28516b;border-radius:5px;background:#102b3d;color:#e8f0f7;font:inherit;font-size:12px}
.metrics{display:flex;gap:10px}
.metrics div{min-width:90px;padding:6px 12px;border:1px solid #1d4158;border-radius:7px;background:#0c2435;text-align:center}
.metrics b{display:block;font-size:17px;color:#54d8ff}
.metrics span{font-size:11px;color:#a4bdcd}
.metric--danger b{color:#ff6472}
.overview-body{flex:1;display:flex;min-height:0}
.map-wrap{flex:1;min-width:0;position:relative}
#map{height:100%}
.map-hint{position:absolute;inset:0;display:grid;place-content:center;color:#8fb1c4;text-align:center;background:#0a1e2d}
.side-panel{width:300px;min-width:300px;overflow-y:auto;padding:12px;background:#0b1c2a;border-left:1px solid #1e4058;display:flex;flex-direction:column;gap:12px}
.panel{background:#102b3d;border:1px solid #1f465f;border-left:4px solid #38d4ff;border-radius:8px;padding:12px;margin:0}
.panel-head{display:flex;justify-content:space-between;align-items:baseline;gap:8px}
.panel-head h3{margin:0;color:#55d8ff;font-size:15px}
.panel-head small{color:#91b7ca;font-size:11px}
.link-btn{border:0;background:none;color:#38d4ff;cursor:pointer;font-size:12px}
.empty{color:#91aab8;text-align:center;padding:18px;font-size:12px}
.hint{color:#8eb0c4;font-size:11px;line-height:1.6;margin:8px 0 0}
.event-list{display:flex;flex-direction:column;gap:6px;margin-top:8px}
.event-card{display:flex;justify-content:space-between;gap:8px;align-items:center;padding:8px;border:1px solid #21475e;border-radius:6px;background:#0e293b}
.event-card>div:first-child{min-width:0}
.event-card b{color:#dcebf4;font-size:12px}
.event-card small{font-size:10px;color:#8eb0c4;display:block}
.event-card>div:last-child{display:flex;gap:5px;align-items:center}
.event-card button{padding:3px 8px;font-size:11px;border:0;border-radius:4px;background:#1a6b87;color:#fff;cursor:pointer}
.event-card button.del-btn{background:#a93643}
.ev-ops button.del-btn{background:#a93643}
.event-card span{font-size:10px;padding:1px 6px;border-radius:8px}
.severity-CRITICAL{border-left:3px solid #ff4d5d}
.severity-HIGH{border-left:3px solid #ff9e49}
.severity-NORMAL{border-left:3px solid #2f7fb5}
.full-card{flex-direction:column;align-items:stretch}
.ev-main b{font-size:13px}
.ev-main p{margin:4px 0;font-size:12px;color:#b8c9d7}
.ev-ops{display:flex;gap:6px;align-items:center;flex-wrap:wrap}
.status{font-size:10px;padding:1px 8px;border-radius:8px}
.status-OPEN{background:#54222d;color:#ff9aa4}
.status-ACKNOWLEDGED{background:#4e3a1f;color:#e8c07a}
.status-DISPATCHED{background:#302650;color:#bba9f1}
.status-IN_PROGRESS{background:#123a55;color:#7cc4e8}
.status-RESOLVED{background:#164d40;color:#62e5b7}
.status-FALSE_ALARM{background:#303a45;color:#bbc5cf}
.status-CANCELLED{background:#442e34;color:#d7adb7}
.alert-feed{display:flex;flex-direction:column;gap:6px;margin-top:8px}
.alert-item{display:flex;gap:8px;align-items:flex-start;padding:7px;border-radius:6px;background:#0e293b;border-left:3px solid #2f7fb5;font-size:11px}
.alert-item span{color:#8eb0c4;white-space:nowrap}
.alert-item p{margin:0;color:#dcebf4;font-size:11px}
.alert-item.danger{border-left-color:#ff4d5d}
.alert-item.warn{border-left-color:#ff9e49}
.badge-sos{background:#e63c4a;color:#fff;font-size:10px;padding:2px 8px;border-radius:8px;display:inline-block}
.badge-vision{background:#f59e0b;color:#fff;font-size:10px;padding:2px 8px;border-radius:8px;display:inline-block}
.badge-manual{background:#2f7fb5;color:#fff;font-size:10px;padding:2px 8px;border-radius:8px;display:inline-block}
.badge-fence{background:#6b7280;color:#fff;font-size:10px;padding:2px 8px;border-radius:8px;display:inline-block}
.badge-alert{color:#ff7180;font-size:11px}
.mission-layout{display:grid;grid-template-columns:1fr 340px;gap:12px;padding:14px}
.mission-grid{display:grid;grid-template-columns:1fr 1fr;gap:10px}
.mission-grid label{display:grid;gap:4px;font-size:12px;color:#a4bdcd}
.mission-grid input,.mission-grid textarea,.mission-grid select{width:100%;padding:7px;border:1px solid #28516b;border-radius:5px;background:#102b3d;color:#e8f0f7;font:inherit}
.mission-grid textarea{resize:vertical}
.target-check{display:flex;align-items:center;gap:14px;flex-wrap:wrap;padding:4px 0}
.target-opt{display:flex;align-items:center;gap:5px;color:#dcebf4;font-size:13px}
.target-opt input{width:auto}
.span2{grid-column:1/-1}
.mission-actions{display:flex;gap:8px;align-items:center}
.mission-actions small{color:#8eb0c4;font-size:11px}
.mission-card p{margin:6px 0;font-size:12px;color:#b8c9d7}
.btn-primary{border:0;border-radius:5px;padding:8px 14px;background:#1a6b87;color:#fff;cursor:pointer;font-size:13px}
.btn-primary:disabled{opacity:.5;cursor:not-allowed}
.events-layout{display:grid;grid-template-columns:1fr 300px;gap:14px;padding:18px;align-items:start}
.compact-form{display:grid;grid-template-columns:1fr 1fr auto;gap:7px;margin-top:10px}
.compact-form input,.compact-form select{min-width:0;width:100%;padding:7px;border:1px solid #28516b;border-radius:5px;background:#102b3d;color:#e8f0f7;font:inherit}
.devices-layout{display:grid;grid-template-columns:1fr;gap:16px;padding:18px;background:var(--ui-bg);align-items:start}.device-column{min-width:0}.device-grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(330px,1fr));gap:12px}.track-panel{min-width:0;min-height:390px}
.device-card{display:flex;flex-direction:column;gap:6px}
.card-head{display:flex;justify-content:space-between;align-items:center}
.card-head h3{margin:0;font-size:15px}
.online,.offline{font-size:11px;padding:2px 8px;border-radius:12px}
.online{background:#164d40;color:#62e5b7}
.offline{background:#54222d;color:#ff9aa4}
.device-card p{margin:3px 0;font-size:11px;color:#b8c9d7}
.device-data-state{font-weight:700}.device-data-state--warn{color:#ffb2ba!important}
.danger{border-left-color:#ff4d5d}
.controls{display:flex;gap:6px;flex-wrap:wrap;margin-top:8px}
.controls button{flex:1;min-width:70px;border:0;border-radius:5px;padding:6px;background:#1a5570;color:white;cursor:pointer;font-size:11px}
.controls button:first-child{background:#a93643}
.controls button:disabled{opacity:.45;cursor:not-allowed}
.device-card small{color:#8eb0c4;font-size:11px}
.track-tools{display:flex;gap:8px;align-items:center;margin-top:8px}
.track-tools select{background:#102b3d;color:#e8f0f7;border:1px solid #28516b;border-radius:5px;padding:6px}
.track-tools span{font-size:11px;color:#9db9c8}
@media(max-width:1100px){.track-panel{min-height:0}}
.fence-form{grid-template-columns:1.2fr 90px 1fr 1fr 80px auto}
.fence-mode{display:flex;gap:6px;margin:8px 0}
.fence-mode button{flex:1;padding:6px;border:1px solid #2f7fb5;border-radius:5px;background:#102b3d;color:#8ad4f2;cursor:pointer;font-size:12px}
.fence-mode button.active{background:#1a6b87;color:#fff;border-color:#38d4ff}
.side-fence-form{display:flex;flex-direction:column;gap:6px;margin:8px 0}
.side-fence-row{display:flex;gap:6px}
.side-fence-row input,.side-fence-row select{flex:1;min-width:0;width:100%;padding:6px;border:1px solid #28516b;border-radius:5px;background:#102b3d;color:#e8f0f7;font:inherit;font-size:12px}
.side-fence-row button{padding:6px 14px;border:0;border-radius:5px;background:#1a6b87;color:#fff;cursor:pointer;font-size:12px}
.side-fence-row .hint{margin:auto 0}
.draw-btn.full{width:100%}
.district-search{display:flex;gap:6px;margin:8px 0}
.district-search input{flex:1;min-width:0;padding:6px;border:1px solid #28516b;border-radius:5px;background:#102b3d;color:#e8f0f7;font:inherit;font-size:12px}
.district-search button{padding:6px 12px;border:0;border-radius:5px;background:#1a6b87;color:#fff;cursor:pointer;font-size:12px}
.search-results{display:flex;flex-direction:column;gap:4px;margin:6px 0;max-height:160px;overflow-y:auto}
.search-result{display:flex;flex-direction:column;gap:2px;padding:5px 8px;border:1px solid #21475e;border-radius:5px;background:#0e293b;color:#dcebf4;cursor:pointer;text-align:left;font-size:12px}
.search-result:hover{background:#1a5570}
.search-result small{color:#8eb0c4;font-size:10px}
.fence-draw-row{margin-top:8px}
.draw-btn{border:1px solid #2f7fb5;border-radius:5px;padding:6px 10px;background:#102b3d;color:#8ad4f2;cursor:pointer;font-size:12px}
.draw-btn.active{background:#1a6b87;color:#fff;border-color:#38d4ff}
.tag-list{display:flex;gap:6px;flex-wrap:wrap;margin-top:8px}
.tag-list span{padding:4px 7px;border-radius:12px;font-size:11px}
.tag-danger{background:#4e2932;color:#ffb2ba}
.tag-safe{background:#19483e;color:#9ae0c6}
.tag-mission{background:#123a55;color:#7cc4e8}
.tag-list button{padding:0 4px;background:transparent;color:inherit;border:0;cursor:pointer}
.camera-layout{display:grid;grid-template-columns:minmax(0,1.6fr) minmax(0,1fr);gap:18px;padding:18px;background:var(--ui-bg);align-items:stretch}.camera-right{display:flex;flex-direction:column;gap:18px;min-width:0}
.snapshot-grid{display:grid;grid-template-columns:repeat(auto-fill,minmax(150px,1fr));gap:8px;margin-top:10px}
.snapshot-item{position:relative;color:#8eb0c4;font-size:10px}
.snapshot-item a{color:#8eb0c4;font-size:10px;text-decoration:none}
.snapshot-item img{width:100%;height:130px;object-fit:cover;border-radius:5px;border:1px solid #28516b;display:block;margin-bottom:3px}
.snap-del{position:absolute;top:2px;right:2px;width:20px;height:20px;border:0;border-radius:4px;background:rgba(230,60,74,.9);color:#fff;cursor:pointer;font-size:14px;line-height:1}
.danger-link{color:#ff7180}
.comm-layout{display:grid;grid-template-columns:minmax(0,1fr) minmax(0,1fr);gap:18px;padding:18px;background:var(--ui-bg);align-items:start}
.chat-log{display:flex;flex-direction:column;gap:7px;flex:1 1 auto;min-height:240px;max-height:440px;overflow:auto;margin-top:10px;padding-right:4px}
.chat-msg{display:flex}
.chat-bubble{background:#0e293b;border:1px solid #21475e;border-radius:9px;padding:8px 10px;max-width:88%}
.chat-bubble-head{display:flex;justify-content:space-between;align-items:center;gap:10px;margin-bottom:3px}
.chat-bubble-head b{color:#55d8ff;font-size:12px}
.chat-bubble p{margin:4px 0;font-size:13px;color:#dcebf4}
.chat-bubble small{color:#8eb0c4;font-size:10px}
.chat-input{display:grid;grid-template-columns:110px 1fr auto;gap:7px;margin-top:10px}
.chat-input select,.chat-input input{padding:7px;border:1px solid #28516b;border-radius:5px;background:#102b3d;color:#e8f0f7;font:inherit}
.chat-input button{border:0;border-radius:5px;padding:7px 12px;background:#1a6b87;color:#fff;cursor:pointer}
.dispatch-form{grid-template-columns:1.3fr 110px 90px 1.3fr auto}
.kanban{display:grid;grid-template-columns:repeat(3,minmax(0,1fr));gap:8px;margin-top:10px}
.kanban-col{background:#0a1c2b;border:1px solid #1f465f;border-radius:6px;padding:8px}
.kanban-col-head{display:flex;justify-content:space-between;align-items:center;margin-bottom:8px}
.kanban-col-head span{font-size:12px;color:#a4bdcd}
.kanban-col-head i{font-style:normal;font-size:11px;background:#1a5570;color:#8ad4f2;border-radius:10px;padding:1px 8px}
.kanban-card{border:1px solid #21475e;border-radius:6px;background:#0e293b;padding:8px;margin-bottom:8px}
.kanban-card-top{display:flex;justify-content:space-between;align-items:flex-start;gap:6px}
.kanban-card-top b{color:#dcebf4;font-size:13px}
.kanban-card small{color:#8eb0c4;font-size:11px;display:block;margin-top:3px}
.kanban-card p{margin:5px 0;font-size:12px;color:#b8c9d7}
.kanban-card-foot{display:flex;justify-content:space-between;align-items:center;margin-top:6px}
.kanban-card-foot button{border:0;border-radius:5px;padding:5px 10px;background:#1a6b87;color:#fff;cursor:pointer}
.guidance-panel,.dispatch-panel{min-height:0}.guidance-panel{display:flex;flex-direction:column}.dispatch-panel{display:flex;flex-direction:column}.kanban{flex:1 1 auto;min-height:200px;max-height:440px;overflow:auto}.comm-summary-strip{display:grid;grid-template-columns:repeat(3,1fr);gap:8px;margin-top:14px;padding-top:14px;border-top:1px solid var(--ui-line)}.comm-summary-strip div{padding:11px 12px;border-radius:10px;background:var(--ui-soft);border:1px solid var(--ui-line)}.comm-summary-strip b{display:block;color:var(--ui-blue);font-size:20px;line-height:1}.comm-summary-strip span{display:block;margin-top:5px;color:var(--ui-muted);font-size:11px}.dispatch-note{margin:14px 0 0;color:var(--ui-muted);font-size:11px;line-height:1.5}
.prio{font-size:10px;padding:1px 7px;border-radius:10px;color:#fff}
.prio-CRITICAL{background:#e63c4a}.prio-HIGH{background:#d97706}.prio-NORMAL{background:#2f7fb5}.prio-LOW{background:#4b6b7a}
.delivery{font-size:10px;padding:1px 7px;border-radius:10px}
.delivery-ACKED,.delivery-PLAYED{background:#164d40;color:#62e5b7}
.delivery-SENT,.delivery-PUBLISHED{background:#123a55;color:#7cc4e8}
.delivery-PENDING,.delivery-QUEUED{background:#4e3a1f;color:#e8c07a}
.delivery-TIMEOUT,.delivery-FAILED{background:#54222d;color:#ff9aa4}
.toast{position:fixed;bottom:16px;left:50%;transform:translateX(-50%);background:#0e293b;border:1px solid #1f465f;border-radius:6px;padding:8px 16px;color:#dcebf4;font-size:12px;z-index:99}
@media(max-width:1100px){
  .sidenav{width:56px;min-width:56px}
  .sidenav nav button span,.sidenav nav button i{margin:0}
  .sidenav nav button{justify-content:center}
  .sidenav nav button i{display:none}
  .brand span,.conn small{display:none}
  .logout-btn{padding:9px 6px;white-space:nowrap}.logout-long{display:none}.logout-short{display:inline}
  .critical-alert{left:68px;right:8px;top:8px;align-items:flex-start}.critical-alert>div:first-child{display:block}.critical-alert span{display:block;margin-top:3px;white-space:normal}.critical-alert-actions{padding-top:2px}
  .overview-body{flex-direction:column}
  .side-panel{width:auto;min-width:0}
  .events-layout,.camera-layout,.comm-layout,.mission-layout{grid-template-columns:1fr}.guidance-panel,.dispatch-panel,.camera-snapshot-panel,.detection-panel{min-height:0}
}

@media (min-width:1101px) and (max-width:1280px){
  .camera-layout{grid-template-columns:minmax(0,1.35fr) minmax(0,1fr)}
}

/* 会议邀请弹窗 */
.invite-modal{position:fixed;inset:0;z-index:200;display:grid;place-items:center;background:rgba(13,28,43,.55);backdrop-filter:blur(2px)}
.invite-card{min-width:320px;max-width:420px;margin:18px;padding:26px 28px;border-radius:16px;background:#fff;box-shadow:0 24px 60px rgba(20,40,70,.22);text-align:center;color:#1d2c49}
.invite-icon{font-size:36px;line-height:1;margin-bottom:10px}
.invite-card h3{margin:0 0 8px;font-size:17px}
.invite-card p{margin:0 0 20px;font-size:13px;color:#4f5d75;line-height:1.55}
.invite-error{margin:0 0 16px!important;padding:10px 12px;border-radius:10px;background:#fff3f3;color:#d4380d;border:1px solid #ffd6d6;font-size:12.5px;line-height:1.5;text-align:left}
.invite-accept:disabled,.invite-reject:disabled{opacity:.6;cursor:default}
.invite-card code{font-family:ui-monospace,"Cascadia Mono",monospace;background:#f2f6fc;padding:2px 7px;border-radius:6px;color:#2f67e7;font-size:13px}
.invite-actions{display:flex;gap:12px;justify-content:center}
.invite-actions button{min-width:96px;padding:9px 16px;border:0;border-radius:10px;font-size:13px;font-weight:600;cursor:pointer;transition:filter .16s ease,transform .16s ease}
.invite-reject{background:#f2f4f8;color:#5a6680;border:1px solid #e2e6f0}
.invite-reject:hover{background:#e9edf5}
.invite-accept{background:#2f67e7;color:#fff;box-shadow:0 8px 18px rgba(47,103,231,.25)}
.invite-accept:hover{filter:brightness(1.05);transform:translateY(-1px)}
@media (max-width:480px){.invite-card{padding:22px 20px}.invite-actions{flex-direction:column}.invite-actions button{width:100%}}

/* 浅色运营后台主题 */
:root{color-scheme:light;--ui-bg:radial-gradient(1200px 600px at 85% -8%, rgba(63,116,246,.12), rgba(63,116,246,0) 60%), radial-gradient(1000px 560px at 0% 105%, rgba(67,185,143,.10), rgba(67,185,143,0) 55%), linear-gradient(155deg, #e4ecf5 0%, #e8eef4 48%, #e1eaf1 100%);--ui-card:#fff;--ui-soft:#f8faff;--ui-blue:#3f74f6;--ui-blue-soft:#edf3ff;--ui-text:#1d2c49;--ui-muted:#7d8ca5;--ui-line:#e5ebf4;--ui-danger:#e75e72;--ui-warning:#f0ad47;--ui-ok:#43b98f}
.app{background:var(--ui-bg);color:var(--ui-text);font-family:"MiSans","HarmonyOS Sans SC","Microsoft YaHei",sans-serif}.workspace{background:var(--ui-bg)}.auth-loading{background:var(--ui-bg);color:var(--ui-muted)}
.sidenav{width:216px;min-width:216px;padding:18px 12px;background:#fff;border-right:1px solid var(--ui-line);box-shadow:4px 0 20px rgba(47,72,112,.035)}
.brand{padding:3px 10px 18px;border-bottom:1px solid var(--ui-line)}.brand b{font-size:22px;letter-spacing:.06em;color:#2f67e7;text-shadow:none}.brand span{color:#8795aa;letter-spacing:.04em}
.sidenav nav{gap:6px;padding-top:3px}.sidenav nav button{min-height:43px;border:1px solid transparent;border-radius:11px;background:transparent;color:#53647c;transition:background .16s ease,color .16s ease,border-color .16s ease}.sidenav nav button:hover{background:#f4f7fc;border-color:#edf1f7;color:#2f4c78}.sidenav nav button.active{background:var(--ui-blue-soft);border-color:#dce7ff;color:#2f67e7;box-shadow:none}.nav-icon{width:18px;height:18px;flex:0 0 18px;opacity:.62;transition:opacity .16s ease,transform .16s ease}.sidenav nav button:hover .nav-icon,.sidenav nav button.active .nav-icon{opacity:1}.sidenav nav button:hover .nav-icon{transform:translateY(-1px)}.nav-dot{background:#ec6377;color:#fff}
.conn{border-top:1px solid var(--ui-line)}.conn small{color:var(--ui-muted)}.logout-btn{border:1px solid var(--ui-line);border-radius:10px;background:#fff;color:#66768d}.logout-btn:hover{background:#f7f9fc;color:#2f4c78}
.demo-tag{display:grid;gap:3px;margin-top:auto;margin-bottom:8px;padding:8px 9px;border:1px solid #f0d9a5;border-radius:9px;background:#fff8e9;color:#9a6a18}.demo-tag strong{font-size:10px}.demo-tag small{overflow:hidden;color:#b08336;font:9px/1.3 ui-monospace,"Cascadia Mono",monospace;text-overflow:ellipsis;white-space:nowrap}
.topbar{min-height:70px;padding:13px 24px;background:#fff;border-bottom:1px solid var(--ui-line);backdrop-filter:none}.topbar h2{color:var(--ui-text);letter-spacing:.02em}.topbar small{color:var(--ui-muted)}
.critical-alert{border:1px solid #f3ccd2;border-left:1px solid #f3ccd2;border-radius:13px;background:#fff4f5;color:#7f2635;box-shadow:0 12px 28px rgba(119,44,56,.1)}.critical-alert span{color:#a14c5a}.critical-alert button{border-color:#df6477;border-radius:9px;background:#df6477;color:#fff}.critical-alert .critical-alert-link{color:#b54154;border-color:#e9a6b1;background:#fff}.critical-alert .critical-alert-dismiss{border-color:#e9a6b1;background:transparent;color:#a14c5a}.critical-alert .critical-alert-dismiss:hover{background:#ffe8ec}
.panel{border:1px solid var(--ui-line);border-left:1px solid var(--ui-line);border-radius:14px;background:#fff;box-shadow:0 7px 24px rgba(42,70,112,.055)}.panel-head h3{color:var(--ui-text)}.panel-head small,.hint,.device-card p,.mission-card p,.device-card small{color:var(--ui-muted)}.link-btn{color:var(--ui-blue);border-radius:8px}.empty{color:#8b98ac}
.metrics div{border:1px solid var(--ui-line);border-radius:12px;background:var(--ui-soft)}.metrics b{color:var(--ui-blue)}.metrics span{color:#718097}.metric--danger b{color:var(--ui-danger)}
.mission-layout,.events-layout,.devices-layout,.camera-layout,.comm-layout{gap:16px;padding:18px;background:var(--ui-bg)}.side-panel{background:transparent;border-left:0}.event-card,.alert-item,.kanban-card,.chat-bubble{border-color:#e7ecf3;border-radius:11px;background:#f8faff}.event-card b,.kanban-card-top b,.chat-bubble p{color:#263954}.event-card small,.alert-item span,.chat-bubble small,.kanban-card small,.kanban-card p{color:#7d8ca5}.alert-item p{color:#43536b}.event-card button,.controls button,.chat-input button,.side-fence-row button,.district-search button,.compact-form>button{border-radius:9px;background:var(--ui-blue)}.event-card button.del-btn,.ev-ops button.del-btn{background:#e46b7d}
.btn-primary{border-radius:10px;background:var(--ui-blue);box-shadow:0 7px 16px rgba(63,116,246,.18)}.btn-primary:hover:not(:disabled){filter:brightness(1.05)}
.mission-grid label{color:#5d6d84}.mission-grid input,.mission-grid textarea,.mission-grid select,.compact-form input,.compact-form select,.chat-input input,.chat-input select,.camera-select,.track-tools select,.side-fence-row input,.side-fence-row select,.district-search input{border:1px solid #dfe6f0;border-radius:10px;background:#fff;color:var(--ui-text)}.mission-grid input:focus,.mission-grid textarea:focus,.mission-grid select:focus,.compact-form input:focus,.compact-form select:focus,.chat-input input:focus,.chat-input select:focus,.camera-select:focus,.track-tools select:focus,.side-fence-row input:focus,.side-fence-row select:focus,.district-search input:focus{outline:3px solid rgba(63,116,246,.14);border-color:#8eacf7}
.fence-mode button,.draw-btn{border-color:#dce4ef;border-radius:10px;background:#f8faff;color:#53647c}.fence-mode button.active,.draw-btn.active{border-color:#aec3f8;background:var(--ui-blue-soft);color:var(--ui-blue);box-shadow:none}.search-result{border-color:#e2e8f1;border-radius:10px;background:#fff;color:var(--ui-text)}.search-result:hover{background:#f2f6ff}.search-result small{color:var(--ui-muted)}
.online{background:#e8f7f1;color:#238464}.offline{background:#fff0f2;color:#c54a5d}.device-card{border-left:1px solid var(--ui-line)}.device-card.danger{border-color:#f0c9cf;background:#fffafb}.controls button{background:#5d83e8}.controls button:first-child{background:#e26779}.track-tools span{color:var(--ui-muted)}
.tag-danger{background:#fff0f2;color:#c84f61}.tag-safe{background:#eaf8f3;color:#298366}.tag-mission{background:#edf3ff;color:#3b68d0}.snapshot-item,.snapshot-item a{color:var(--ui-muted)}.snapshot-item img{border-color:var(--ui-line);border-radius:11px}
.chat-bubble-head b{color:#3568dd}.kanban-col{border:1px solid var(--ui-line);border-radius:12px;background:#f8faff}.kanban-col-head span{color:#5f6f86}.kanban-col-head i{background:#e9f0ff;color:#3b68d0}.kanban-card-foot button{border-radius:9px;background:var(--ui-blue)}
.status-OPEN{background:#fff0f2;color:#c64b5e}.status-ACKNOWLEDGED{background:#fff6e8;color:#a86c11}.status-DISPATCHED{background:#f1edff;color:#7656bd}.status-IN_PROGRESS{background:#edf3ff;color:#3b68d0}.status-RESOLVED{background:#eaf8f3;color:#298366}.status-FALSE_ALARM{background:#eef1f4;color:#6e7c8b}.status-CANCELLED{background:#f5edef;color:#8d5f69}.delivery-ACKED,.delivery-PLAYED{background:#eaf8f3;color:#298366}.delivery-SENT,.delivery-PUBLISHED{background:#edf3ff;color:#3b68d0}.delivery-PENDING,.delivery-QUEUED{background:#fff6e8;color:#a86c11}.delivery-TIMEOUT,.delivery-FAILED{background:#fff0f2;color:#c64b5e}
.toast{border:1px solid #dce4ef;border-radius:11px;background:#fff;color:var(--ui-text);box-shadow:0 14px 34px rgba(42,62,97,.15)}

/* ===== UI 增强：字号放大 · 克制美术质感 ===== */
.app{font-size:16px;line-height:1.55}
.sidenav nav button{font-size:14.5px;min-height:47px;font-weight:600}
.brand{padding:3px 10px 18px;border-bottom:1px solid var(--ui-line);position:relative}
.brand::after{content:"";position:absolute;left:10px;right:10px;bottom:-1px;height:2px;background:linear-gradient(90deg,#2f67e7,#7aa0f4);border-radius:2px}
.brand b{font-size:24px;letter-spacing:.04em;background:linear-gradient(95deg,#2f67e7,#5e8df0);-webkit-background-clip:text;background-clip:text;color:transparent}
.topbar{background:linear-gradient(180deg,#ffffff,#f7fbff)}
.topbar h2{font-size:20px}
.panel{padding:14px 16px;transition:box-shadow .2s ease,transform .2s ease}
.panel:hover{box-shadow:0 14px 32px rgba(42,70,112,.11);transform:translateY(-2px)}
.panel-head h3{font-size:16px}
.metrics div{transition:transform .16s ease,box-shadow .16s ease}
.metrics div:hover{transform:translateY(-2px);box-shadow:0 10px 22px rgba(42,70,112,.1)}
.mission-layout,.events-layout,.devices-layout,.camera-layout,.comm-layout{gap:18px;padding:22px}
.btn-primary,.event-card button,.controls button,.chat-input button,.side-fence-row button,.district-search button,.compact-form>button,.kanban-card-foot button{border-radius:11px;transition:filter .16s ease,transform .16s ease}
.btn-primary:hover:not(:disabled),.event-card button:hover,.controls button:hover,.chat-input button:hover{filter:brightness(1.06);transform:translateY(-1px)}
.device-card p,.mission-card p,.event-card b,.kanban-card-top b,.chat-bubble p,.ev-main p{font-size:13.5px;color:#33445f}
.event-card small,.alert-item p,.alert-item span,.device-card small,.kanban-card small,.chat-bubble small,.hint{font-size:12px}
.online,.offline{font-size:11.5px;padding:2px 9px}
/* ===== 输入框放大 + 克制美术加工（不强行撑满，保持自然高度） ===== */
/* 输入框：稍微放大，更舒适的可点击/可输入区域，但高度依旧自然 */
.mission-grid input,.mission-grid textarea,.mission-grid select,
.compact-form input,.compact-form select,
.chat-input input,.chat-input select,
.camera-select,.track-tools select,
.side-fence-row input,.side-fence-row select,
.district-search input{
  padding:10px 13px;font-size:14px;line-height:1.5;
  transition:border-color .16s ease,box-shadow .16s ease;
}
.mission-grid textarea{min-height:96px;padding:11px 13px;line-height:1.55}
.chat-input input,.chat-input select{padding:10px 12px;font-size:14px}
.mission-grid label{font-size:13.5px;color:#5d6d84}
/* 占位符更柔和 */
.mission-grid input::placeholder,.mission-grid textarea::placeholder,
.chat-input input::placeholder,.compact-form input::placeholder,
.district-search input::placeholder,.side-fence-row input::placeholder{color:#aab4c4}
/* 聚焦态更精致：仅描边 + 微阴影，不拉伸框体 */
.mission-grid input:focus,.mission-grid textarea:focus,.mission-grid select:focus,
.compact-form input:focus,.compact-form select:focus,
.chat-input input:focus,.chat-input select:focus,
.camera-select:focus,.track-tools select:focus,
.side-fence-row input:focus,.side-fence-row select:focus,
.district-search input:focus{
  outline:3px solid rgba(63,116,246,.16);border-color:#8eacf7;
  box-shadow:0 2px 10px rgba(63,116,246,.08)
}
/* 空状态：留白更舒服，但不强行占满整屏 */
.empty,.empty-state,.no-data{padding:40px 24px;color:var(--ui-muted)}
/* 卡片/面板：克制的悬浮抬升，无任何诡异底条 */
.panel{padding:16px 18px;transition:box-shadow .2s ease,transform .2s ease}
.panel:hover{box-shadow:0 12px 28px rgba(42,70,112,.1);transform:translateY(-2px)}
.panel-head h3{font-size:16px}
.metrics div{transition:transform .16s ease,box-shadow .16s ease}
.metrics div:hover{transform:translateY(-2px);box-shadow:0 10px 22px rgba(42,70,112,.09)}

/* ===== 页面切换：滑入 ===== */
@keyframes viewSlideIn{from{opacity:0;transform:translate3d(28px,0,0)}to{opacity:1;transform:none}}
.view-enter{animation:viewSlideIn .3s cubic-bezier(.22,.61,.36,1) both}
/* 尊重系统「减少动态效果」设置 */
@media (prefers-reduced-motion:reduce){.view-enter{animation:none}}

/* ===== 全局动效与精致增强 · 救援指挥主题（克制专业） ===== */
@keyframes cardIn{from{opacity:0;transform:translateY(10px)}to{opacity:1;transform:none}}
@keyframes alertBreathe{0%,100%{box-shadow:0 12px 28px rgba(119,44,56,.10)}50%{box-shadow:0 15px 40px rgba(223,100,119,.32)}}
/* 卡片浮现：挂载时一次淡入上浮，不与常驻面板冲突 */
.panel{animation:cardIn .42s cubic-bezier(.22,.61,.36,1) both}
/* 列表 stagger：核心列表项逐条淡入 */
.event-list>.event-card,.kanban-col>.kanban-card,.device-grid>.device-card,.account-list-rows>.account-row,.meeting-list>.meeting-item,.alert-feed>.alert-item{animation:cardIn .42s cubic-bezier(.22,.61,.36,1) both}
.event-list>.event-card:nth-child(2),.kanban-col>.kanban-card:nth-child(2),.device-grid>.device-card:nth-child(2),.account-list-rows>.account-row:nth-child(2),.meeting-list>.meeting-item:nth-child(2),.alert-feed>.alert-item:nth-child(2){animation-delay:.05s}
.event-list>.event-card:nth-child(3),.kanban-col>.kanban-card:nth-child(3),.device-grid>.device-card:nth-child(3),.account-list-rows>.account-row:nth-child(3),.meeting-list>.meeting-item:nth-child(3),.alert-feed>.alert-item:nth-child(3){animation-delay:.10s}
.event-list>.event-card:nth-child(4),.kanban-col>.kanban-card:nth-child(4),.device-grid>.device-card:nth-child(4),.account-list-rows>.account-row:nth-child(4),.meeting-list>.meeting-item:nth-child(4),.alert-feed>.alert-item:nth-child(4){animation-delay:.15s}
.event-list>.event-card:nth-child(5),.kanban-col>.kanban-card:nth-child(5),.device-grid>.device-card:nth-child(5),.account-list-rows>.account-row:nth-child(5),.meeting-list>.meeting-item:nth-child(5),.alert-feed>.alert-item:nth-child(5){animation-delay:.20s}
.event-list>.event-card:nth-child(6),.kanban-col>.kanban-card:nth-child(6),.device-grid>.device-card:nth-child(6),.account-list-rows>.account-row:nth-child(6),.meeting-list>.meeting-item:nth-child(6),.alert-feed>.alert-item:nth-child(6){animation-delay:.25s}
.event-list>.event-card:nth-child(7),.kanban-col>.kanban-card:nth-child(7),.device-grid>.device-card:nth-child(7),.account-list-rows>.account-row:nth-child(7),.meeting-list>.meeting-item:nth-child(7),.alert-feed>.alert-item:nth-child(7){animation-delay:.30s}
.event-list>.event-card:nth-child(8),.kanban-col>.kanban-card:nth-child(8),.device-grid>.device-card:nth-child(8),.account-list-rows>.account-row:nth-child(8),.meeting-list>.meeting-item:nth-child(8),.alert-feed>.alert-item:nth-child(8){animation-delay:.35s}
.event-list>.event-card:nth-child(n+9),.kanban-col>.kanban-card:nth-child(n+9),.device-grid>.device-card:nth-child(n+9),.account-list-rows>.account-row:nth-child(n+9),.meeting-list>.meeting-item:nth-child(n+9),.alert-feed>.alert-item:nth-child(n+9){animation-delay:.40s}
/* 面板 hover 抬升需覆盖入场动画的 fill 终态 */
.panel:hover{transform:translateY(-2px)!important}
/* 按钮微交互：按下回弹 */
.btn-primary,.event-card button,.controls button,.chat-input button,.side-fence-row button,.district-search button,.compact-form>button,.kanban-card-foot button,.invite-accept,.invite-reject,.primary-action,.copy-room,.media-switch{transition:filter .16s ease,transform .16s ease,background .16s ease,border-color .16s ease}
.btn-primary:active:not(:disabled),.event-card button:active:not(:disabled),.controls button:active:not(:disabled),.chat-input button:active,.side-fence-row button:active,.district-search button:active,.compact-form>button:active,.kanban-card-foot button:active,.primary-action:active:not(:disabled),.copy-room:active,.media-switch:active{transform:scale(.97)}
/* 侧边导航：活动项左侧色条，强化当前位置感 */
.sidenav nav button{position:relative;overflow:hidden}
.sidenav nav button.active::before{content:"";position:absolute;left:0;top:9px;bottom:9px;width:3px;border-radius:0 3px 3px 0;background:linear-gradient(180deg,#2f67e7,#5e8df0);box-shadow:0 0 8px rgba(63,116,246,.5)}
/* 卡片顶部微渐变描边，呼应登录页质感 */
.panel{position:relative}
.panel::before{content:"";position:absolute;left:14px;right:14px;top:0;height:2px;border-radius:0 0 3px 3px;background:linear-gradient(90deg,#3f74f6,#45c2d4);opacity:.55}
/* 紧急告警呼吸光晕，强化应急张力 */
.critical-alert{animation:alertBreathe 2.4s ease-in-out infinite}
@media (prefers-reduced-motion:reduce){
  .panel,.event-card,.kanban-card,.device-card,.account-row,.meeting-item,.alert-item,.critical-alert{animation:none}
  .panel::before{display:none}
}

/* ===== 宽屏演示密度：让首页及业务页在常见桌面首屏完整可见 ===== */
@media (min-width:900px) and (max-height:1400px){
  .app{font-size:14px;line-height:1.45}
  .sidenav{width:198px;min-width:198px;padding:12px 10px}
  .brand{padding:2px 8px 12px}
  .brand b{font-size:21px}
  .sidenav nav{gap:3px;padding-top:2px}
  .sidenav nav button{min-height:40px;padding:7px 9px;font-size:13px;gap:8px;border-radius:9px}
  .sidenav nav button.active::before{top:8px;bottom:8px}
  .nav-icon{width:17px;height:17px;flex-basis:17px}
  .conn{padding-top:10px}
  .logout-btn{padding:8px 7px}
  .topbar{min-height:58px;padding:9px 18px}
  .topbar h2{font-size:18px}
  .topbar small{font-size:10px}
  .mission-layout,.events-layout,.devices-layout,.camera-layout,.comm-layout{gap:12px;padding:14px}
  .panel{padding:12px 14px}
  .panel-head h3{font-size:15px}
  .panel-head small,.hint{font-size:11px}
  .metrics{gap:8px}
  .metrics div{padding:10px 11px}
  .empty,.empty-state,.no-data{padding:28px 18px}
}

/* 宽屏高视口使用可读的中等密度，避免侧栏和业务页缩成缩略图 */
@media (min-width:1200px) and (min-height:800px) and (max-height:1400px){
  .app{font-size:16px;line-height:1.55}
  .sidenav{width:216px;min-width:216px;padding:18px 12px}
  .brand{padding:3px 10px 18px}
  .brand b{font-size:24px}
  .sidenav nav{gap:6px;padding-top:3px}
  .sidenav nav button{min-height:43px;padding:9px 11px;font-size:14px;gap:10px;border-radius:11px}
  .nav-icon{width:18px;height:18px;flex-basis:18px}
  .topbar{min-height:70px;padding:13px 24px}
  .topbar h2{font-size:20px}
  .topbar small{font-size:11px}
  .mission-layout,.events-layout,.devices-layout,.camera-layout,.comm-layout{gap:16px;padding:18px}
  .panel{padding:14px 16px}
  .panel-head h3{font-size:16px}
  .panel-head small,.hint{font-size:12px}
  .metrics{gap:10px}
  .metrics div{padding:12px 14px}
}

/* Small embedded/mobile widths: keep a slim icon rail so the map is not squeezed to a strip. */
@media (max-width:720px){
  .sidenav{flex:0 0 56px!important;width:56px!important;min-width:56px!important;padding:10px 5px!important}
  .sidenav .brand{padding:4px 0 9px;text-align:center}
  .sidenav .brand b{font-size:16px}
  .sidenav .brand span,.sidenav .nav-label,.sidenav .conn small,.sidenav .demo-tag{display:none!important}
  .sidenav nav{gap:3px;padding-top:5px}
  .sidenav nav button{justify-content:center;min-height:37px;padding:6px 3px;gap:0}
  .sidenav nav button.active::before{top:7px;bottom:7px}
  .sidenav .nav-icon{margin:0!important}
  .sidenav .nav-dot{position:absolute;top:0;right:0;min-width:14px;padding:1px 3px;font-size:9px}
  .sidenav .conn{justify-content:center;padding:7px 2px}
  .sidenav .logout-btn{padding:7px 3px}
  .critical-alert{left:62px!important;right:7px!important;top:7px!important;padding:9px 10px}
  .critical-alert-actions{gap:4px}
}

</style>
