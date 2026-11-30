<script setup>
import { computed } from 'vue'
import { useRescue } from '../composables/useRescue.js'
import AiActionButton from './AiActionButton.vue'
const {
  chatMessages, guidances, deviceRows, events, guidanceDraft, dispatchDraft, dispatchColumns, selectedMapEvent, selectedMapEventId, selectedMapDispatches,
  formatTime, deliveryLabel, statusLabel, sendGuidance, createDispatch, changeDispatchStatus, retryDispatch,
  deviceDisplayId,
} = useRescue()
const commStats = computed(() => ({ guidance: guidances.value.length, contactable: deviceRows.value.filter((device) => device.online).length, pending: dispatchColumns.value.find((item) => item.status === 'PENDING')?.items.length || 0, active: dispatchColumns.value.find((item) => item.status === 'IN_PROGRESS')?.items.length || 0, done: dispatchColumns.value.find((item) => item.status === 'DONE')?.items.length || 0 }))
const quickGuidance = ['保持通信在线并每 5 分钟回报', '请确认现场人员与周边风险', '前往定位点后先观察再行动']
function useQuickGuidance(content) { guidanceDraft.content = content }
const linkedEvent = computed(() => events.value.find((event) => event.id === dispatchDraft.value.eventId) || null)
const selectedDevice = computed(() => deviceRows.value.find((device) => device.deviceId === dispatchDraft.value.assignedDeviceId) || null)
const deliveryRetryable = (task) => ['FAILED', 'TIMEOUT', 'QUEUED'].includes(task.deliveryStatus)
const pendingGuidance = computed(() => chatMessages.value.filter(item => !['ACKED', 'PLAYED'].includes(item.deliveryStatus)).length)
</script>

<template>
  <div class="view">
    <header class="topbar"><h2>通讯指挥</h2><small>语音指导下发 · 调度工单</small></header>
    <section class="comm-layout">
      <article class="panel guidance-panel">
        <div class="panel-head"><h3>远程语音指导</h3></div>
        <div class="chat-log">
          <div v-for="guide in chatMessages" :key="guide.id" class="chat-msg"><div class="chat-bubble">
            <div class="chat-bubble-head"><b>{{ deviceDisplayId(guide.deviceId) }}</b><span class="delivery" :class="`delivery-${guide.deliveryStatus}`">{{ deliveryLabel(guide.deliveryStatus) }}</span></div>
            <p>{{ guide.content }}</p><small>{{ formatTime(guide.createdAt) }}</small>
          </div></div>
          <p v-if="!guidances.length" class="empty">暂无指导消息</p>
        </div>
        <div class="comm-ai-row"><AiActionButton kind="GUIDANCE" :subject-id="guidanceDraft.deviceId" question="请根据当前任务和设备状态生成一条简短、可执行的现场指挥话术" label="生成指挥话术" compact/></div>
        <form class="chat-input" @submit.prevent="sendGuidance">
          <select v-model="guidanceDraft.deviceId" :disabled="!deviceRows.length"><option v-if="!deviceRows.length" value="">暂无设备上报</option><option v-for="device in deviceRows" :key="device.deviceId" :value="device.deviceId">{{ device.displayId }}</option></select>
          <input v-model="guidanceDraft.content" required maxlength="200" :disabled="!deviceRows.length" placeholder="发一条现场指导…">
          <button :disabled="!deviceRows.length">发送</button>
        </form>
        <div v-if="selectedMapEvent" class="guidance-linked-event"><span>当前地图事件</span><b>{{ selectedMapEvent.summary || deviceDisplayId(selectedMapEvent.deviceId) }}</b><small>发送后自动写入该事件时间线</small></div>
        <div class="guidance-quick"><div class="subsection-head"><b>常用指令</b><small>点击后可修改，再发送</small></div><div class="quick-guidance-list"><button v-for="content in quickGuidance" :key="content" type="button" @click="useQuickGuidance(content)">{{ content }}</button></div></div>
        <div class="comm-summary-strip"><div><b>{{ commStats.guidance }}</b><span>已发送指导</span></div><div><b>{{ commStats.contactable }}</b><span>在线设备</span></div><div><b>{{ pendingGuidance }}</b><span>未确认指导</span></div></div>
      </article>
      <article class="panel dispatch-panel">
        <div class="panel-head"><h3>调度工单</h3></div>
        <form class="compact-form dispatch-form" @submit.prevent="createDispatch">
          <input v-model="dispatchDraft.title" required maxlength="100" placeholder="调度任务，如：支援 A 区搜索">
          <select v-model="dispatchDraft.assignedDeviceId" :disabled="!deviceRows.length"><option v-if="!deviceRows.length" value="">暂无设备上报</option><option v-for="device in deviceRows" :key="device.deviceId" :value="device.deviceId">{{ device.displayId }}</option></select>
          <select v-model="dispatchDraft.priority"><option>CRITICAL</option><option>HIGH</option><option>NORMAL</option><option>LOW</option></select>
          <input v-model="dispatchDraft.details" maxlength="500" placeholder="补充说明" class="span2">
          <button :disabled="!deviceRows.length">创建</button>
        </form>
        <div v-if="linkedEvent" class="dispatch-linked-event"><span>关联事件</span><b>{{ linkedEvent.summary || deviceDisplayId(linkedEvent.deviceId) }}</b><em :class="`status status-${linkedEvent.status}`">{{ statusLabel(linkedEvent.status) }}</em></div>
        <div v-if="selectedMapEvent" class="map-linked-dispatch"><span>地图已定位</span><b>{{ selectedMapEvent.summary || deviceDisplayId(selectedMapEvent.deviceId) }}</b><small>{{ selectedMapDispatches.length ? `下方已突出 ${selectedMapDispatches.length} 张关联工单` : '该事件尚未创建调度工单' }}</small></div>
        <div class="kanban">
          <div class="kanban-col" v-for="col in dispatchColumns" :key="col.status">
            <div class="kanban-col-head"><span>{{ col.label }}</span><i>{{ col.items.length }}</i></div>
            <div class="kanban-card" v-for="task in col.items" :key="task.id" :class="{ 'map-linked': selectedMapEventId && task.eventId === selectedMapEventId }">
              <div class="kanban-card-top"><b>{{ task.title }}</b><span class="prio" :class="`prio-${task.priority}`">{{ task.priority }}</span></div>
              <small>{{ task.assignedDeviceId || '未指派' }}<template v-if="task.eventId"> · 关联事件 #{{ task.eventId }}</template></small><p>{{ task.details || '无补充说明' }}</p>
              <div class="kanban-card-foot"><span class="delivery" :class="`delivery-${task.deliveryStatus}`">{{ deliveryLabel(task.deliveryStatus) }}</span><button v-if="deliveryRetryable(task)" @click="retryDispatch(task.id)">重试下发</button><button v-if="col.advance" @click="changeDispatchStatus(task.id, col.advance)">{{ col.action }}</button></div>
            </div>
            <p v-if="!col.items.length" class="empty">暂无</p>
          </div>
        </div>
        <div class="dispatch-checks"><span>下发前检查</span><b :class="{ warning: !selectedDevice?.online }">{{ selectedDevice?.online ? '✓ 设备在线' : '△ 设备状态未知/离线' }}</b><b :class="{ warning: dispatchDraft.eventId && linkedEvent?.status !== 'ACKNOWLEDGED' }">{{ dispatchDraft.eventId ? (linkedEvent?.status === 'ACKNOWLEDGED' ? '✓ 事件已确认' : '△ 事件状态需复核') : '○ 未关联事件' }}</b><b>✓ 优先级已复核</b></div>
        <p class="dispatch-note">送达状态只说明任务是否到达设备；“开始/完成”才表示现场处置进度。离线、失败和超时任务可从卡片直接重试。</p>
      </article>
    </section>
  </div>
</template>

<style scoped>
.comm-layout{flex:1;min-height:0;grid-template-columns:minmax(0,.75fr) minmax(0,1.25fr);grid-template-rows:minmax(0,1fr);align-items:stretch;overflow:hidden}
.guidance-panel,.dispatch-panel{height:100%;min-width:0;min-height:0;overflow:hidden}
.chat-log{min-height:0;max-height:none}
.chat-msg,.chat-bubble{width:100%;max-width:100%;min-width:0}
.chat-bubble p,.kanban-card p,.kanban-card small,.kanban-card-top b{overflow-wrap:anywhere}
.chat-input{grid-template-columns:130px minmax(0,1fr) auto}
.chat-input input,.chat-input select,.dispatch-form input,.dispatch-form select{width:100%;min-width:0}
.dispatch-form{grid-template-columns:minmax(0,1fr) 132px 100px;gap:8px}
.dispatch-form .span2{grid-column:1/3}
.dispatch-form>button{grid-column:3;border:0;color:#fff;min-height:36px;cursor:pointer}
.kanban{min-height:0;max-height:none;align-items:stretch}
.kanban-col{min-height:0;overflow:auto}
.kanban-card-foot{gap:5px;flex-wrap:wrap}
.comm-summary-strip,.dispatch-checks,.dispatch-note{flex:0 0 auto}
.guidance-quick{margin-top:14px;padding:11px 12px;border:1px solid var(--ui-line);border-radius:11px;background:var(--ui-soft)}
.subsection-head{display:flex;align-items:center;justify-content:space-between;gap:8px}.subsection-head b{color:var(--ui-text);font-size:12px}.subsection-head small{color:var(--ui-muted);font-size:10px}.quick-guidance-list{display:flex;gap:7px;flex-wrap:wrap;margin-top:8px}.quick-guidance-list button{padding:7px 9px;border:1px solid #cbdcf5;border-radius:8px;background:#fff;color:#5177a6;font-size:10px;cursor:pointer}.quick-guidance-list button:hover{border-color:#7da2f7;background:var(--ui-blue-soft)}
.dispatch-checks{display:flex;align-items:center;gap:8px;flex-wrap:wrap;margin-top:14px;padding:10px 11px;border:1px solid var(--ui-line);border-radius:10px;background:var(--ui-soft);color:var(--ui-muted);font-size:10px}.dispatch-checks span{font-weight:700;color:var(--ui-text);margin-right:2px}.dispatch-checks b{padding:4px 7px;border-radius:6px;background:#eaf8f2;color:#258b6d;font-weight:600}.map-linked-dispatch{display:grid;grid-template-columns:auto minmax(0,1fr);gap:4px 8px;align-items:center;margin-top:9px;padding:8px 10px;border:1px solid #a9c4f4;border-radius:9px;background:#f2f7ff;font-size:11px}.map-linked-dispatch span{padding:3px 6px;border-radius:6px;background:#dfeaff;color:#376bd3;font-size:9px}.map-linked-dispatch b{overflow:hidden;color:var(--ui-text);text-overflow:ellipsis;white-space:nowrap}.map-linked-dispatch small{grid-column:1/-1;color:var(--ui-muted);font-size:10px}.kanban-card.map-linked{border-color:#7ea5f3;box-shadow:0 0 0 3px rgba(75,123,230,.13)}
.dispatch-checks b.warning{background:#fff6e8;color:#a86c11}.dispatch-linked-event{display:flex;align-items:center;gap:8px;margin-top:9px;padding:8px 10px;border:1px solid #dce6f4;border-radius:9px;background:#f8faff;font-size:11px}.dispatch-linked-event span{color:var(--ui-muted)}.dispatch-linked-event b{min-width:0;overflow:hidden;color:var(--ui-text);text-overflow:ellipsis;white-space:nowrap}.dispatch-linked-event em{margin-left:auto;font-style:normal;white-space:nowrap}.guidance-linked-event{display:grid;grid-template-columns:auto minmax(0,1fr);gap:3px 8px;align-items:center;margin-top:9px;padding:7px 9px;border:1px solid #cfe0f6;border-radius:9px;background:#f4f8ff;font-size:10px}.guidance-linked-event span{color:#5b82bd}.guidance-linked-event b{overflow:hidden;color:var(--ui-text);text-overflow:ellipsis;white-space:nowrap}.guidance-linked-event small{grid-column:1/-1;color:var(--ui-muted);font-size:9px}
@media(max-width:1100px){.comm-layout{display:grid;grid-template-columns:minmax(0,1fr);grid-template-rows:none;overflow:visible}.guidance-panel,.dispatch-panel{height:auto;overflow:visible}.chat-log,.kanban{max-height:440px;min-height:220px}.kanban-col{overflow:visible}}
@media(max-width:600px){.dispatch-form{grid-template-columns:repeat(2,minmax(0,1fr))}.dispatch-form>input:first-child,.dispatch-form .span2{grid-column:1/-1}.dispatch-form>button{grid-column:2}.kanban{grid-template-columns:minmax(0,1fr)}.chat-input{grid-template-columns:minmax(0,1fr) auto}.chat-input select{grid-column:1/-1}}
</style>
