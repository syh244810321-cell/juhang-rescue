<script setup>
import { computed, ref } from 'vue'
import { useRescue } from '../composables/useRescue.js'
import AiActionButton from './AiActionButton.vue'
const {
  events, dispatches, openEvents, deviceRows, eventDraft, eventTypeLabel, typeBadgeClass, statusLabel, severityLabel, deliveryLabel, formatTime,
  selectedTimelineEventId, eventTimeline, eventTimelineLoading, eventTimelineMessage,
  selectedEvidenceEventId, eventEvidence, eventEvidenceLoading, eventEvidenceMessage, eventEvidenceUpdatingId,
  selectedMapEventId, createEvent, changeEventStatus, dispatchForEvent, isEventTerminal, toggleEventTimeline, focusEventOnMap,
  toggleEventEvidence, reviewEventEvidence, exportEventEvidence,
  deviceDisplayId,
} = useRescue()
const terminalEvents = computed(() => [...events.value].filter(event => isEventTerminal(event.status)).sort((a, b) => new Date(b.occurredAt) - new Date(a.occurredAt)))
const historyEvents = computed(() => terminalEvents.value.slice(0, 12))
const eventStats = computed(() => ({ open: openEvents.value.length, high: openEvents.value.filter(event => ['HIGH', 'CRITICAL'].includes(event.severity)).length, resolved: terminalEvents.value.length, total: events.value.length }))
const selectedTimelineEvent = computed(() => events.value.find(event => event.id === selectedTimelineEventId.value) || null)
const selectedEvidenceEvent = computed(() => events.value.find(event => event.id === selectedEvidenceEventId.value) || null)
const correctedClass = ref('person')
const printGeneratedAt = ref('')
const timelineActionLabels = {
  CREATED: '事件创建',
  STATUS_CHANGED: '状态变更',
  EVIDENCE_REVIEWED: '证据复核',
  GUIDANCE_SENT: '现场指导',
  DISPATCH_CREATED: '创建调度',
  DISPATCH_SENT: '任务已发送',
  DISPATCH_DELIVERY_ACKED: '设备已确认',
  DISPATCH_DELIVERY_FAILED: '任务送达失败',
  DISPATCH_DELIVERY_TIMEOUT: '任务送达超时',
  DISPATCH_STATUS_CHANGED: '调度状态变更',
  DISPATCH_RETRIED: '重试下发',
}
function timelineActionLabel(action) { return timelineActionLabels[action] || action }
function eventDispatches(eventId) { return dispatches.value.filter((task) => task.eventId === eventId) }
function evidenceStatusLabel(status) { return ({ PENDING: '待复核', CONFIRMED: '已确认', FALSE_POSITIVE: '已排除', CORRECTED: '已修正', UNDECIDABLE: '暂无法判断' })[status] || status }
function confidenceText(value) { return Number.isFinite(Number(value)) ? `${Math.round(Number(value) * 100)}%` : '未上报' }
function boxCount(boxesJson) { try { return Array.isArray(JSON.parse(boxesJson || '[]')) ? JSON.parse(boxesJson || '[]').length : 0 } catch (_) { return 0 } }
function printEventBrief(event) {
  if (!event) return
  printGeneratedAt.value = new Date().toLocaleString()
  window.print()
}
</script>

<template>
  <div class="view">
    <header class="topbar"><h2>事件处置</h2><small>事件由设备/识别自动产生，指挥端负责确认与办结</small></header>
    <section class="events-layout">
      <article class="panel">
        <div class="panel-head"><h3>事件列表（{{ openEvents.length }} 项待处置）</h3></div>
        <div class="event-list full">
          <div v-for="event in openEvents.slice(0, 50)" :key="event.id" class="event-card full-card" :class="[`severity-${event.severity || 'NORMAL'}`, { 'map-selected': selectedMapEventId === event.id }]">
            <div class="ev-main">
              <b :class="typeBadgeClass(event.type)">{{ eventTypeLabel(event.type) }} · {{ deviceDisplayId(event.deviceId) }}</b>
              <p>{{ event.summary || '事件' }}</p>
              <small>{{ formatTime(event.occurredAt) }} · 位置 {{ event.latitude != null ? event.latitude.toFixed(4) + ', ' + event.longitude.toFixed(4) : '未定位' }}</small>
              <div v-if="eventDispatches(event.id).length" class="event-dispatch-summary"><span>关联工单</span><small v-for="task in eventDispatches(event.id)" :key="task.id">#{{ task.id }} {{ task.title }} · {{ deliveryLabel(task.deliveryStatus) }}</small></div>
            </div>
            <div class="ev-ops">
              <span :class="`status status-${event.status}`">{{ statusLabel(event.status) }}</span>
              <button v-if="event.status === 'OPEN'" @click="changeEventStatus(event.id, 'ACKNOWLEDGED')">确认</button>
              <button v-if="event.status === 'ACKNOWLEDGED' || event.status === 'DISPATCHED'" @click="changeEventStatus(event.id, 'IN_PROGRESS')">开始处置</button>
              <button v-if="!isEventTerminal(event.status)" @click="changeEventStatus(event.id, 'RESOLVED')">办结</button>
              <button v-if="event.latitude != null && event.longitude != null" @click="focusEventOnMap(event)">地图定位</button>
              <AiActionButton kind="EVENT" :subject-id="event.id" label="AI处置建议" compact />
              <button @click="toggleEventTimeline(event)">{{ selectedTimelineEventId === event.id ? '收起时间线' : '时间线' }}</button>
              <button v-if="event.type === 'VISION'" @click="toggleEventEvidence(event)">{{ selectedEvidenceEventId === event.id ? '收起证据' : '识别证据' }}</button>
              <button v-if="event.status === 'ACKNOWLEDGED'" @click="dispatchForEvent(event)">派单</button>
              <button v-if="event.status === 'OPEN' || event.status === 'ACKNOWLEDGED'" class="del-btn" @click="changeEventStatus(event.id, 'FALSE_ALARM')">误报</button>
              <button v-if="!isEventTerminal(event.status)" class="del-btn" @click="changeEventStatus(event.id, 'CANCELLED')">取消</button>
            </div>
          </div>
          <div v-if="!openEvents.length" class="event-empty"><div class="event-empty-icon">✓</div><div><strong>当前没有待处置事件</strong><p>设备或摄像头上报事件后会自动出现在这里；也可以在右侧登记现场情况。</p></div></div>
        </div>
        <section v-if="selectedEvidenceEvent" class="evidence-panel" aria-live="polite">
          <div class="panel-head"><div><span class="history-kicker">VISION EVIDENCE</span><h3>{{ deviceDisplayId(selectedEvidenceEvent.deviceId) }} · 识别证据复核</h3></div><div class="evidence-head-actions"><button class="link-btn" @click="exportEventEvidence(selectedEvidenceEvent)">导出复核清单</button><button class="link-btn" @click="toggleEventEvidence(selectedEvidenceEvent)">收起</button></div></div>
          <p class="evidence-helper">证据和人工结论会留在该事件时间线中；低置信度识别不会自动建卡。</p>
          <p v-if="eventEvidenceLoading" class="timeline-message">正在读取证据…</p>
          <p v-else-if="eventEvidenceMessage && !eventEvidence.length" class="timeline-message">{{ eventEvidenceMessage }}</p>
          <div v-else class="evidence-list">
            <article v-for="evidence in eventEvidence" :key="evidence.id" class="evidence-item">
              <img v-if="evidence.snapshotUrl" :src="evidence.snapshotUrl" alt="识别时关联的现场快照" class="evidence-image">
              <div v-else class="evidence-image evidence-image-empty">无<br>快照</div>
              <div class="evidence-main"><div class="evidence-title"><b>{{ evidence.detectedClass || '未标注类别' }}</b><span :class="`evidence-status evidence-${evidence.reviewStatus}`">{{ evidenceStatusLabel(evidence.reviewStatus) }}</span></div><p>置信度 {{ confidenceText(evidence.confidence) }} · {{ evidence.modelVersion || '模型版本未上报' }} · {{ boxCount(evidence.boxesJson) }} 个目标框</p><small>{{ formatTime(evidence.capturedAt) }} · {{ evidence.reviewedBy ? `复核人 ${evidence.reviewedBy}` : '等待人工复核' }}</small></div>
              <div v-if="evidence.reviewStatus === 'PENDING'" class="evidence-actions"><button :disabled="eventEvidenceUpdatingId === evidence.id" @click="reviewEventEvidence(selectedEvidenceEvent.id, evidence.id, 'CONFIRMED')">确认目标</button><button :disabled="eventEvidenceUpdatingId === evidence.id" class="del-btn" @click="reviewEventEvidence(selectedEvidenceEvent.id, evidence.id, 'FALSE_POSITIVE')">排除误报</button><label>修正为<select v-model="correctedClass" :disabled="eventEvidenceUpdatingId === evidence.id"><option value="person">人员</option><option value="cat">猫</option><option value="dog">狗</option><option value="other">其他</option></select></label><button :disabled="eventEvidenceUpdatingId === evidence.id" @click="reviewEventEvidence(selectedEvidenceEvent.id, evidence.id, 'CORRECTED', correctedClass)">提交修正</button></div>
              <small v-else class="evidence-result">{{ evidence.reviewedClass ? `人工标注：${evidence.reviewedClass}` : evidenceStatusLabel(evidence.reviewStatus) }}</small>
            </article>
          </div>
          <p v-if="eventEvidenceMessage && eventEvidence.length" class="evidence-feedback">{{ eventEvidenceMessage }}</p>
        </section>
      </article>
      <aside class="side-panel">
        <article class="panel">
          <div class="panel-head"><h3>人工登记</h3><small>现场情况记录</small></div>
          <form class="compact-form" @submit.prevent="createEvent">
            <select v-model="eventDraft.deviceId" :disabled="!deviceRows.length"><option v-if="!deviceRows.length" value="">暂无设备上报</option><option v-for="device in deviceRows" :key="device.deviceId" :value="device.deviceId">{{ device.displayId }}</option></select>
            <select v-model="eventDraft.severity"><option>CRITICAL</option><option>HIGH</option><option>NORMAL</option></select>
            <input v-model="eventDraft.summary" required maxlength="200" placeholder="发现情况 / 事件摘要" class="span2">
            <button class="btn-primary" :disabled="!deviceRows.length">登记</button>
          </form>
        </article>
        <article class="panel duty-panel">
          <div class="panel-head"><h3>当前值守</h3><small>人工确认优先</small></div>
          <div class="duty-list"><div><span class="duty-icon">⌖</span><div><b>先确认位置</b><small>定位有效后再安排队员</small></div></div><div><span class="duty-icon">▣</span><div><b>再查看影像</b><small>需要时使用现场快照辅助判断</small></div></div><div><span class="duty-icon">↗</span><div><b>最后下发指令</b><small>调度前检查设备在线状态</small></div></div></div>
        </article>
        <article class="panel">
          <div class="panel-head"><h3>事件统计</h3></div>
          <div class="event-stat-strip side-stat"><div><b>{{ eventStats.open }}</b><span>待处置</span></div><div><b>{{ eventStats.high }}</b><span>高优先级</span></div><div><b>{{ eventStats.resolved }}</b><span>已办结</span></div><div><b>{{ eventStats.total }}</b><span>累计事件</span></div></div>
        </article>
        <article class="panel">
          <div class="event-playbook-head"><div><span class="history-kicker">RESPONSE PLAYBOOK</span><h4>值守处置流程</h4></div><small>按事件状态逐步推进，避免遗漏</small></div>
          <div class="event-playbook-steps">
            <div><span>01</span><b>接收</b><small>设备、摄像头或人工登记</small></div>
            <div><span>02</span><b>确认</b><small>核对来源、时间与位置</small></div>
            <div><span>03</span><b>处置</b><small>查看定位、影像并派单</small></div>
            <div><span>04</span><b>归档</b><small>办结后保留复盘记录</small></div>
          </div>
        </article>
        <article class="panel">
          <div class="panel-head"><h3>状态图例</h3><small>快速识别事件状态</small></div>
          <div class="legend-grid">
            <span class="legend-item"><i class="status-OPEN"></i>待确认</span>
            <span class="legend-item"><i class="status-ACKNOWLEDGED"></i>已确认</span>
            <span class="legend-item"><i class="status-DISPATCHED"></i>已派遣</span>
            <span class="legend-item"><i class="status-IN_PROGRESS"></i>处置中</span>
            <span class="legend-item"><i class="status-RESOLVED"></i>已办结</span>
            <span class="legend-item"><i class="status-FALSE_ALARM"></i>误报</span>
            <span class="legend-item"><i class="status-CANCELLED"></i>已取消</span>
          </div>
        </article>
      </aside>
    </section>
    <section v-if="selectedTimelineEvent" class="panel timeline-panel" aria-live="polite">
      <div class="panel-head"><div><span class="history-kicker">EVENT TIMELINE</span><h3>{{ eventTypeLabel(selectedTimelineEvent.type) }} · {{ deviceDisplayId(selectedTimelineEvent.deviceId) }}</h3></div><div class="timeline-head-actions"><button class="link-btn" @click="printEventBrief(selectedTimelineEvent)">打印简报</button><button class="link-btn" @click="toggleEventTimeline(selectedTimelineEvent)">收起</button></div></div>
      <p v-if="eventTimelineLoading" class="timeline-message">正在读取时间线…</p>
      <p v-else-if="eventTimelineMessage" class="timeline-message">{{ eventTimelineMessage }}</p>
      <ol v-else class="timeline-list">
        <li v-for="item in eventTimeline" :key="item.id">
          <time>{{ formatTime(item.occurredAt) }}</time>
          <span class="timeline-dot"></span>
          <div><b>{{ timelineActionLabel(item.action) }}</b><small>{{ item.fromStatus ? statusLabel(item.fromStatus) + ' → ' : '' }}{{ statusLabel(item.toStatus) }} · 操作者 {{ item.actor }}</small><p v-if="item.note">{{ item.note }}</p></div>
        </li>
      </ol>
    </section>
    <section v-if="selectedTimelineEvent" class="event-print-brief" aria-hidden="true">
      <header class="print-brief-header">
        <div><span>JUHANG RESCUE · OPERATIONS</span><h1>事件处置简报</h1><p>用于现场交接、复盘与归档，内容来自当前事件已记录的数据。</p></div>
        <div class="print-brief-meta">生成时间：{{ printGeneratedAt || '打印时生成' }}<br>事件编号：#{{ selectedTimelineEvent.id }}</div>
      </header>
      <div class="print-brief-grid">
        <div><small>事件类型</small><b>{{ eventTypeLabel(selectedTimelineEvent.type) }}</b></div>
        <div><small>关联设备</small><b>{{ selectedTimelineEvent.deviceId ? deviceDisplayId(selectedTimelineEvent.deviceId) : '未关联设备' }}</b></div>
        <div><small>当前状态</small><b>{{ statusLabel(selectedTimelineEvent.status) }}</b></div>
        <div><small>严重程度</small><b>{{ severityLabel(selectedTimelineEvent.severity) }}</b></div>
        <div><small>发生时间</small><b>{{ formatTime(selectedTimelineEvent.occurredAt) }}</b></div>
        <div><small>位置</small><b>{{ selectedTimelineEvent.latitude != null ? `${selectedTimelineEvent.latitude.toFixed(4)}, ${selectedTimelineEvent.longitude.toFixed(4)}` : '未定位' }}</b></div>
      </div>
      <div class="print-brief-section"><h2>事件摘要</h2><p>{{ selectedTimelineEvent.summary || '未填写事件摘要' }}</p></div>
      <div class="print-brief-section"><h2>关联调度</h2><div v-if="eventDispatches(selectedTimelineEvent.id).length" class="print-brief-list"><div v-for="task in eventDispatches(selectedTimelineEvent.id)" :key="`print-dispatch-${task.id}`"><b>#{{ task.id }} {{ task.title }}</b><span>{{ task.assignedDeviceId || '未指定设备' }} · {{ task.priority || 'NORMAL' }} · {{ deliveryLabel(task.deliveryStatus) }}</span><small>{{ task.details || '无补充说明' }}</small></div></div><p v-else class="print-muted">当前事件尚未关联调度任务。</p></div>
      <div class="print-brief-section"><h2>识别证据</h2><div v-if="selectedEvidenceEventId === selectedTimelineEvent.id && eventEvidence.length" class="print-brief-list"><div v-for="evidence in eventEvidence" :key="`print-evidence-${evidence.id}`"><b>{{ evidence.detectedClass || '未标注类别' }} · {{ evidenceStatusLabel(evidence.reviewStatus) }}</b><span>置信度 {{ confidenceText(evidence.confidence) }} · {{ boxCount(evidence.boxesJson) }} 个目标框 · {{ evidence.modelVersion || '模型版本未上报' }}</span><small>{{ evidence.reviewedBy ? `复核人 ${evidence.reviewedBy}` : '尚未人工复核' }}</small></div></div><p v-else class="print-muted">识别证据尚未展开或该事件没有可复核证据；如需图片与复核详情，请先在页面展开“识别证据”。</p></div>
      <div class="print-brief-section"><h2>事件时间线</h2><div v-if="eventTimeline.length" class="print-brief-list"><div v-for="item in eventTimeline" :key="`print-timeline-${item.id}`"><b>{{ timelineActionLabel(item.action) }}</b><span>{{ formatTime(item.occurredAt) }} · 操作者 {{ item.actor || '系统' }}</span><small v-if="item.note">{{ item.note }}</small></div></div><p v-else class="print-muted">时间线尚在加载或暂无记录。</p></div>
      <footer>炬航搜救协同平台 · 本简报不替代现场人员的安全确认与指挥决策</footer>
    </section>
    <section class="panel history-panel" aria-label="历史事件记录">
      <div class="panel-head"><div><span class="history-kicker">EVENT ARCHIVE</span><h3>历史事件记录</h3></div><small>最近办结的 12 项事件</small></div>
      <div v-if="historyEvents.length" class="history-list">
        <div v-for="event in historyEvents" :key="`history-${event.id}`" class="history-row" :class="{ 'map-selected': selectedMapEventId === event.id }">
          <div class="history-type"><span :class="typeBadgeClass(event.type)">{{ eventTypeLabel(event.type) }}</span><b>{{ event.deviceId ? deviceDisplayId(event.deviceId) : '未关联设备' }}</b></div>
          <p>{{ event.summary || '事件已办结' }}</p>
          <time>{{ formatTime(event.occurredAt) }}</time>
          <span :class="`history-resolved status-${event.status}`">{{ statusLabel(event.status) }}</span>
          <button v-if="event.latitude != null && event.longitude != null" class="history-timeline-btn" @click="focusEventOnMap(event)">地图定位</button>
          <button class="history-timeline-btn" @click="toggleEventTimeline(event)">时间线</button>
          <button v-if="event.type === 'VISION'" class="history-timeline-btn" @click="toggleEventEvidence(event)">识别证据</button>
        </div>
      </div>
      <div v-else class="history-empty"><span>✓</span><div><strong>暂无历史事件</strong><small>事件办结后会自动归档到这里，便于复盘和追踪。</small></div></div>
    </section>
  </div>
</template>

<style scoped>
.timeline-panel{margin:0 18px 18px;padding:16px 18px}.timeline-head-actions{display:flex;align-items:center;gap:10px}.timeline-message{margin:10px 0 0;color:var(--ui-muted);font-size:12px}.timeline-list{display:grid;gap:0;margin:12px 0 0;padding:0;list-style:none}.timeline-list li{display:grid;grid-template-columns:150px 14px 1fr;gap:10px;min-height:54px}.timeline-list time{padding-top:2px;color:#8a9bb0;font-size:11px}.timeline-dot{position:relative;width:9px;height:9px;margin-top:4px;border:2px solid #fff;border-radius:50%;background:var(--ui-blue);box-shadow:0 0 0 2px #bfd0fa}.timeline-dot::after{position:absolute;top:11px;bottom:-39px;left:3px;width:1px;background:#dce5f4;content:""}.timeline-list li:last-child .timeline-dot::after{display:none}.timeline-list b{display:block;color:var(--ui-text);font-size:12px}.timeline-list small{display:block;margin-top:3px;color:var(--ui-muted);font-size:11px}.timeline-list p{margin:4px 0 0;color:#5d7189;font-size:11px}.history-panel{margin:0 18px 18px;padding:16px 18px}.history-kicker{display:block;margin-bottom:3px;color:#7d9abb;font-size:10px;letter-spacing:.12em;font-weight:700}.history-list{display:grid;gap:7px}.history-row{display:grid;grid-template-columns:minmax(150px,1fr) minmax(220px,2fr) minmax(150px,1fr) auto auto auto auto;align-items:center;gap:10px;padding:10px 12px;border:1px solid #e2ebf4;border-radius:10px;background:#f9fbfe}.map-selected{border-color:#7199f2!important;box-shadow:0 0 0 3px rgba(68,119,236,.14)}.history-type{display:flex;align-items:center;gap:8px;min-width:0}.history-type b{overflow:hidden;color:#36536d;font-size:12px;text-overflow:ellipsis;white-space:nowrap}.history-type span{padding:4px 7px;border-radius:6px;font-size:10px;white-space:nowrap}.history-row p{margin:0;overflow:hidden;color:#647e94;font-size:12px;text-overflow:ellipsis;white-space:nowrap}.history-row time{color:#94a5b4;font-size:11px}.history-resolved{padding:4px 8px;border-radius:6px;background:#eaf8f2;color:#258b6d;font-size:10px;white-space:nowrap}.history-resolved.status-FALSE_ALARM{background:#eef1f4;color:#6e7c8b}.history-resolved.status-CANCELLED{background:#f5edef;color:#8d5f69}.history-timeline-btn{padding:4px 8px;border:1px solid #d5e0ef;border-radius:7px;background:#fff;color:var(--ui-blue);font-size:10px;cursor:pointer}.history-empty{display:flex;align-items:center;gap:12px;padding:18px 12px;border:1px dashed #d8e6f2;border-radius:10px;background:#fbfdff}.history-empty>span{display:grid;place-items:center;width:34px;height:34px;border-radius:50%;background:#eaf8f2;color:#2a9b77;font-size:18px}.history-empty strong{display:block;color:#58748b;font-size:13px}.history-empty small{display:block;margin-top:4px;color:#9aacba;font-size:11px}@media(max-width:760px){.timeline-list li{grid-template-columns:1fr}.timeline-dot{display:none}.history-row{grid-template-columns:1fr;gap:6px}.history-row p{white-space:normal}.history-resolved{justify-self:start}}
.evidence-panel{margin:14px 0 0;padding:14px 0 0;border-top:1px solid #e1eaf4}.evidence-head-actions{display:flex;gap:10px}.evidence-helper{margin:6px 0 0;color:var(--ui-muted);font-size:12px}.evidence-list{display:grid;gap:8px;margin-top:12px}.evidence-item{display:grid;grid-template-columns:128px minmax(260px,1fr) minmax(280px,auto);align-items:center;gap:12px;padding:10px;border:1px solid #dde7f4;border-radius:10px;background:#fbfdff}.evidence-image{display:block;width:128px;height:82px;object-fit:cover;border:1px solid #dce5ef;border-radius:8px;background:#eff4fa}.evidence-image-empty{display:grid;place-items:center;color:#8ba0b6;font-size:11px;line-height:1.5;text-align:center}.evidence-title{display:flex;align-items:center;gap:8px}.evidence-title b{color:var(--ui-text);font-size:13px}.evidence-status{padding:3px 7px;border-radius:999px;background:#fff4df;color:#a86708;font-size:10px;font-weight:700}.evidence-CONFIRMED{background:#e8f8ef;color:#238264}.evidence-FALSE_POSITIVE{background:#f2f4f7;color:#657587}.evidence-CORRECTED{background:#edf2ff;color:#3f6fd1}.evidence-UNDECIDABLE{background:#f4eff9;color:#7551a1}.evidence-main p{margin:5px 0 0;color:#607991;font-size:11px}.evidence-main small{display:block;margin-top:4px;color:#91a1b1;font-size:10px}.evidence-actions{display:flex;align-items:center;justify-content:flex-end;gap:6px;flex-wrap:wrap}.evidence-actions button{padding:5px 8px;border:1px solid #cbdaf0;border-radius:7px;background:#fff;color:var(--ui-blue);font-size:10px;cursor:pointer}.evidence-actions button.del-btn{border-color:#ecc9d0;color:#b84e60}.evidence-actions button:disabled,.evidence-actions select:disabled{opacity:.55;cursor:wait}.evidence-actions label{display:flex;align-items:center;gap:4px;color:#71859b;font-size:10px}.evidence-actions select{max-width:76px;padding:4px;border:1px solid #d4e0ef;border-radius:6px;background:#fff;color:#435a73;font-size:10px}.evidence-result{justify-self:end;color:#607991;font-size:10px}.evidence-feedback{margin:10px 0 0;color:#3171d5;font-size:11px}@media(max-width:900px){.evidence-item{grid-template-columns:112px 1fr}.evidence-image{width:112px}.evidence-actions,.evidence-result{grid-column:1/-1;justify-self:start;justify-content:flex-start}}@media(max-width:560px){.evidence-head-actions{gap:6px}.evidence-item{grid-template-columns:1fr}.evidence-image{width:100%;height:150px}}
.event-dispatch-summary{display:flex;align-items:center;gap:6px;flex-wrap:wrap;margin-top:8px}.event-dispatch-summary>span{padding:3px 7px;border-radius:6px;background:#edf3ff;color:#3b68d0;font-size:10px}.event-dispatch-summary small{padding:3px 7px;border:1px solid #dbe5f2;border-radius:6px;background:#fff;color:#657994;font-size:10px}.event-stat-strip{display:grid;grid-template-columns:repeat(4,1fr);gap:8px;margin:14px 0 4px}.event-stat-strip div{padding:10px 12px;border:1px solid var(--ui-line);border-radius:10px;background:var(--ui-soft)}.event-stat-strip b{display:block;color:var(--ui-blue);font-size:20px;line-height:1}.event-stat-strip span{display:block;margin-top:5px;color:var(--ui-muted);font-size:11px}.event-empty{display:flex;align-items:center;gap:14px;margin-top:12px;padding:22px 16px;border:1px dashed #d8e2f2;border-radius:11px;background:#fbfdff}.event-empty-icon{display:grid;place-items:center;width:42px;height:42px;border-radius:14px;background:#eaf8f2;color:#2a9b77;font-size:20px}.event-empty strong{display:block;color:var(--ui-text);font-size:14px}.event-empty p{margin:5px 0 0;color:var(--ui-muted);font-size:12px;line-height:1.5}
.event-playbook{margin-top:16px;padding:14px 14px 12px;border:1px solid var(--ui-line);border-radius:12px;background:linear-gradient(135deg,#f8fbff,#f3f7ff)}.event-playbook-head{display:flex;align-items:flex-end;justify-content:space-between;gap:10px}.event-playbook-head h4{margin:0;color:var(--ui-text);font-size:15px}.event-playbook-head>small{color:var(--ui-muted);font-size:11px}.event-playbook-steps{display:grid;grid-template-columns:repeat(4,1fr);gap:8px;margin-top:11px}.event-playbook-steps>div{position:relative;padding:10px 10px 9px;border-radius:10px;background:#fff;border:1px solid #e4edf8}.event-playbook-steps span{display:block;color:var(--ui-blue);font-size:10px;font-weight:700;letter-spacing:.08em}.event-playbook-steps b{display:block;margin-top:5px;color:var(--ui-text);font-size:12px}.event-playbook-steps small{display:block;margin-top:4px;color:var(--ui-muted);font-size:10px;line-height:1.4}.duty-panel{margin-top:12px}.duty-list{display:grid;gap:8px}.duty-list>div{display:flex;align-items:center;gap:9px;padding:9px 10px;border:1px solid var(--ui-line);border-radius:10px;background:var(--ui-soft)}.duty-icon{display:grid;place-items:center;width:28px;height:28px;border-radius:9px;background:var(--ui-blue-soft);color:var(--ui-blue);font-size:15px}.duty-list b{display:block;color:var(--ui-text);font-size:12px}.duty-list small{display:block;margin-top:3px;color:var(--ui-muted);font-size:10px}
.event-stat-strip.side-stat{grid-template-columns:repeat(2,1fr);margin:6px 0 0}
.legend-grid{display:grid;grid-template-columns:1fr 1fr;gap:9px;margin-top:8px}
.legend-item{display:flex;align-items:center;gap:7px;color:var(--ui-text);font-size:12px}
.legend-item i{width:12px;height:12px;border-radius:5px;flex:0 0 12px;display:inline-block}
.legend-item .status-OPEN{background:#c64b5e}.legend-item .status-ACKNOWLEDGED{background:#a86c11}.legend-item .status-DISPATCHED{background:#7c5ac7}.legend-item .status-IN_PROGRESS{background:#3b68d0}.legend-item .status-RESOLVED{background:#298366}.legend-item .status-FALSE_ALARM{background:#7a8797}.legend-item .status-CANCELLED{background:#8d6d73}
@media(max-width:680px){.event-stat-strip{grid-template-columns:repeat(2,1fr)}}
@media(max-width:760px){.event-playbook-steps{grid-template-columns:repeat(2,1fr)}.event-playbook-head{align-items:flex-start;flex-direction:column}}
.event-print-brief{display:none}
@media print{
  :global(body){margin:0;background:#fff!important}
  .view{padding:0!important;background:#fff!important}
  .view> :not(.event-print-brief){display:none!important}
  .event-print-brief{display:block!important;max-width:none;min-height:100vh;padding:28px 34px;background:#fff;color:#172b40;font-family:Arial,"Microsoft YaHei",sans-serif}
  .print-brief-header{display:flex;align-items:flex-start;justify-content:space-between;gap:24px;padding-bottom:18px;border-bottom:2px solid #2d6cdf}
  .print-brief-header span{color:#2d6cdf;font-size:10px;font-weight:700;letter-spacing:.16em}
  .print-brief-header h1{margin:8px 0 5px;font-size:26px}
  .print-brief-header p{margin:0;color:#687f96;font-size:12px}
  .print-brief-meta{min-width:180px;color:#687f96;font-size:11px;line-height:1.8;text-align:right}
  .print-brief-grid{display:grid;grid-template-columns:repeat(3,1fr);gap:10px;margin:18px 0}
  .print-brief-grid>div{padding:10px 12px;border:1px solid #dce6f2;border-radius:8px;background:#f7faff}
  .print-brief-grid small{display:block;color:#8194a8;font-size:10px}
  .print-brief-grid b{display:block;margin-top:4px;color:#1d3c5b;font-size:12px}
  .print-brief-section{margin-top:17px}
  .print-brief-section h2{margin:0 0 7px;padding-bottom:5px;border-bottom:1px solid #e3eaf2;color:#284967;font-size:14px}
  .print-brief-section>p{margin:0;color:#4e687f;font-size:12px;line-height:1.6}
  .print-brief-list{display:grid;gap:6px}
  .print-brief-list>div{display:grid;grid-template-columns:minmax(210px,1fr) minmax(230px,1fr) minmax(160px,1.2fr);gap:10px;padding:7px 9px;border:1px solid #e2eaf3;border-radius:6px;background:#fbfdff}
  .print-brief-list b{color:#284967;font-size:11px}
  .print-brief-list span,.print-brief-list small{color:#667f95;font-size:10px;line-height:1.45}
  .print-muted{color:#8194a8!important}
  .event-print-brief footer{margin-top:28px;padding-top:10px;border-top:1px solid #e3eaf2;color:#91a0ae;font-size:10px}
}
</style>
