<script setup>
import { computed, onMounted, ref, watch } from 'vue'
import { useRescue } from '../composables/useRescue.js'
import { useLiveKitCall } from '../composables/useLiveKitCall.js'
import EdgeMediaMonitor from './EdgeMediaMonitor.vue'
import LiveKitCall from './LiveKitCall.vue'
import LiveKitStudio from './LiveKitStudio.vue'

const { deviceRowsWithType, cameras, demoMode } = useRescue()
const call = useLiveKitCall()
const communicationMode = ref('devices')
// 只有真正拿到房间号并完成连接后，才把页面切换成「会议中」。
// 旧状态可能只留下 active，导致打开栏目时误显示一个空的 LiveKit 房间。
const meetingActive = computed(() => Boolean(call.active.value && call.connected.value && call.roomId.value.trim()))
const selectedHelmetId = ref('')

const helmetDevices = computed(() => deviceRowsWithType.value.filter(item => item.type === 'HELMET' && !String(item.deviceId).startsWith('camera')))
const wristbandDevices = computed(() => deviceRowsWithType.value.filter(item => ['VEST', 'WRISTBAND', 'BAND'].includes(item.type)))
const visibleDevices = computed(() => [...helmetDevices.value, ...wristbandDevices.value])
const onlineDeviceList = computed(() => visibleDevices.value.filter(item => item.online))
const activeHelmetId = computed(() => selectedHelmetId.value || helmetDevices.value[0]?.deviceId || cameras.value[0]?.helmetId || 'helmet_01')
const activeCameraId = computed(() => cameras.value.find(camera => camera.helmetId === activeHelmetId.value)?.cameraId || '')


watch(helmetDevices, items => { if (items.length && !selectedHelmetId.value) selectedHelmetId.value = items[0].deviceId }, { immediate: true })
onMounted(() => {
  // 半初始化状态不是可用会议，清掉后回到原来的会议配置入口。
  if (call.active.value && (!call.connected.value || !call.roomId.value.trim())) call.leaveCall()
})
</script>

<template>
  <section class="view communication-workspace">
    <header class="topbar communication-workspace__topbar"><div><h2>音视频通信</h2><small>{{ communicationMode === 'devices' ? '网页指挥台与现场设备实时互联' : '网页与 App 人员会议管理' }}</small></div><span><i></i>不会自动发起通话</span></header>

    <main class="communication-workspace__body">
      <nav class="communication-switch" aria-label="通信类型切换">
        <button type="button" :class="{ active: communicationMode === 'devices' }" @click="communicationMode = 'devices'"><b>现场设备通信</b><small>设备画面与声音 · 网页语音传话</small></button>
        <button type="button" :class="{ active: communicationMode === 'people' }" @click="communicationMode = 'people'"><b>人员网页 / App 会议</b><small>账号邀请 · 视频会议</small></button>
      </nav>

      <template v-if="communicationMode === 'devices'">
      <section class="communication-intro" aria-label="通信范围说明">
        <div><span>REAL-TIME COMMUNICATION</span><h3>先选现场设备，再接入声音或画面</h3><p>网站接收现场声音和摄像头画面，并向设备传话。实际连接取决于设备在线状态和当前网络；不会自动启动麦克风。</p></div>
        <div class="communication-intro__stats"><b>{{ onlineDeviceList.length }}</b><span>台设备在线</span></div>
      </section>

      <section class="communication-flow" aria-label="设备通信控制台">
        <article class="communication-panel command-panel">
          <header class="communication-panel__head"><div><span>指挥台 ↔ 现场设备</span><h3>现场音视频与指挥传话</h3><p>查看关联摄像头画面、收听头盔声音，并向头盔扬声器传话；不向设备下传网页视频。</p></div><label>目标头盔<select v-model="selectedHelmetId"><option v-for="device in helmetDevices" :key="device.deviceId" :value="device.deviceId">{{ device.displayId }}</option><option v-if="!helmetDevices.length" value="helmet_01">helmet_01</option></select></label></header>
          <EdgeMediaMonitor :key="activeHelmetId" :device-id="activeHelmetId" :camera-id="activeCameraId" :demo-mode="demoMode" />
        </article>

      </section>
      </template>

      <section v-else class="people-meeting" aria-label="人员网页与 App 会议">
        <header class="people-meeting__head"><span>PERSONNEL MEETING</span><h3>人员网页 / App 会议</h3><p>从已注册账号中邀请成员，设置网页 ↔ 网页、App ↔ App 或网页 ↔ App 的会议方式与音视频权限。</p></header>
        <div class="people-meeting__content">
          <LiveKitStudio v-if="!meetingActive" embedded />
          <LiveKitCall v-else mode="full" @close="call.leaveCall" />
        </div>
      </section>
    </main>
  </section>
</template>

<style scoped>
.communication-workspace{background:var(--ui-bg);color:var(--ui-text)}
.communication-workspace__body{flex:1;min-height:0;overflow:auto;padding:18px 22px 30px}
.communication-switch{display:flex;gap:8px;width:max-content;max-width:100%;padding:5px;border:1px solid #d9e5f2;border-radius:13px;background:#f8fbff}
.communication-switch button{display:grid;gap:2px;min-width:190px;padding:9px 13px;border:0;border-radius:9px;background:transparent;color:#647991;text-align:left;cursor:pointer}
.communication-switch button b{font-size:12px}.communication-switch button small{font-size:10px}
.communication-switch button.active{background:#fff;color:#245fd7;box-shadow:0 3px 10px rgba(36,95,215,.12)}
.communication-intro,.communication-panel,.people-meeting{border:1px solid var(--ui-line);border-radius:16px;background:#fff;box-shadow:0 8px 24px rgba(42,70,112,.055)}
.communication-intro{display:flex;justify-content:space-between;align-items:center;gap:24px;margin-top:16px;padding:20px 22px}
.communication-intro span,.communication-panel__head>div>span,.people-meeting__head>span{display:block;color:#5d7da2;font-size:10px;font-weight:800;letter-spacing:.11em}
.communication-intro h3{margin:7px 0 4px;color:#203751;font-size:19px}.communication-intro p{margin:0;color:#647991;font-size:12px;line-height:1.65}
.communication-intro__stats{display:grid;justify-items:end;min-width:100px;padding-left:20px;border-left:1px solid #e7edf4}.communication-intro__stats b{color:#2f73e8;font-size:26px;line-height:1}.communication-intro__stats span{margin-top:5px;letter-spacing:0;color:#7d8ca5;font-size:11px;font-weight:500}
.communication-flow{display:grid;grid-template-columns:minmax(0,1fr);gap:18px;align-items:start;margin-top:18px}
.communication-panel{min-width:0;overflow:hidden}.communication-panel__head{display:flex;justify-content:space-between;align-items:flex-start;gap:18px;padding:20px 22px 16px;border-bottom:1px solid #e7edf4}.communication-panel__head h3{margin:6px 0 4px;color:#203751;font-size:19px}.communication-panel__head p{max-width:580px;margin:0;color:#647991;font-size:12px;line-height:1.65}.communication-panel__head label{display:grid;gap:6px;min-width:150px;color:#5d7285;font-size:11px;font-weight:700}.communication-panel__head select{min-width:0;padding:9px 10px;border:1px solid #dfe6f0;border-radius:10px;background:#fff;color:#203751;font:inherit}
.peer-panel__content{display:grid;gap:16px;padding:20px 22px 14px}.peer-panel__content label{display:grid;gap:6px;color:#5d7285;font-size:12px;font-weight:700}.peer-panel__content select{min-width:0;padding:10px 11px;border:1px solid #dfe6f0;border-radius:10px;background:#fff;color:#203751;font:inherit}.device-pair{display:grid;grid-template-columns:minmax(0,1fr) auto minmax(0,1fr);align-items:end;gap:10px}.device-pair>span{padding-bottom:11px;color:#8b98ac;font-size:18px}.peer-panel__action,.peer-panel__cancel{width:100%;min-height:42px}.peer-panel__cancel{border:1px solid #f0cdd2;border-radius:10px;background:#fff4f5;color:#b54a5c;cursor:pointer}.peer-panel__cancel:disabled{opacity:.6;cursor:not-allowed}.peer-panel__empty{display:grid;gap:7px;margin:20px 22px;padding:22px 18px;border:1px dashed #dbe4f0;border-radius:12px;background:#f8faff;text-align:center}.peer-panel__empty b{color:#334c6d;font-size:14px}.peer-panel__empty p{margin:0;color:#7d8ca5;font-size:12px;line-height:1.6}.peer-panel__state{display:flex;align-items:flex-start;gap:8px;margin:0;padding:14px 22px 20px;color:#718097;font-size:11px;line-height:1.5}.peer-panel__state i{width:8px;height:8px;flex:none;margin-top:4px;border-radius:50%;background:#a8b5c5}.peer-panel__state i.ringing{background:#f0ad47;box-shadow:0 0 0 4px #fff3dc}.peer-panel__state i.active{background:#2db385;box-shadow:0 0 0 4px #dff5ec}
.people-meeting{overflow:hidden;margin-top:18px}.people-meeting__head{padding:20px 22px 16px;border-bottom:1px solid #e7edf4}.people-meeting__head h3{margin:6px 0;color:#203751;font-size:18px}.people-meeting__head p{margin:0;color:#647991;font-size:12px;line-height:1.65}.people-meeting__content{padding:0 20px 20px}.people-meeting :deep(.calls-view){display:block;flex:none;height:auto;min-height:0;margin-top:0;background:transparent;overflow:visible}.people-meeting :deep(.calls-view > .topbar){display:none}.people-meeting :deep(.studio-body){padding:18px 0 24px;overflow:visible;gap:18px}.people-meeting :deep(.studio-main){gap:14px}.people-meeting :deep(.meeting-sidebar){top:0;max-height:none;min-height:220px}.people-meeting :deep(.create-section),.people-meeting :deep(.join-section){padding:20px}.people-meeting :deep(.member-box){margin-top:18px;padding:16px}.people-meeting :deep(.member-body){grid-template-columns:minmax(0,1fr) 224px;gap:14px}.people-meeting :deep(.member-left .account-search){width:min(100%,300px)}.people-meeting :deep(.member-right){margin-top:0}.people-meeting :deep(.account-list-rows){height:240px}
@media(max-width:900px){.communication-flow{grid-template-columns:1fr}.communication-panel__head{display:grid}.communication-panel__head label{min-width:0}.communication-intro{align-items:flex-start}.communication-intro__stats{justify-items:start}.people-meeting :deep(.member-body){grid-template-columns:minmax(0,1fr)}.people-meeting :deep(.member-right){width:auto}}
@media(max-width:700px){.communication-workspace__body{padding:14px 14px 24px}.communication-switch{width:100%;display:grid;grid-template-columns:1fr 1fr}.communication-switch button{min-width:0;padding:8px}.communication-switch button small{line-height:1.4}.communication-intro{display:grid;padding:16px}.communication-intro__stats{justify-items:start;padding:12px 0 0;border-top:1px solid #e7edf4;border-left:0}.communication-panel__head{padding:16px}.peer-panel__content{padding:16px}.peer-panel__empty{margin:16px}.peer-panel__state{padding:12px 16px 16px}.people-meeting__head{padding:18px 16px}.people-meeting__content{padding:0 14px 16px}}
</style>
