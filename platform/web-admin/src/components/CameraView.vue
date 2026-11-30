<script setup>
import { onBeforeUnmount, ref } from 'vue'
import { useRescue } from '../composables/useRescue.js'
import AiActionButton from './AiActionButton.vue'
const {
  cameras, selectedCameraId, selectedCamera, cameraState, cameraBusy, snapshots, detectionEvents, formatTime, capturePhoto, imageUrl, deleteSnapshot, clearSnapshots, loadCameraSnapshots,
  deviceDisplayId,
} = useRescue()
const referencePhotoUrl = ref('')
const referencePhotoName = ref('')
function chooseReferencePhoto(event) {
  const file = event.target.files?.[0]
  if (!file) return
  if (referencePhotoUrl.value) URL.revokeObjectURL(referencePhotoUrl.value)
  referencePhotoUrl.value = URL.createObjectURL(file)
  referencePhotoName.value = file.name
  event.target.value = ''
}
function clearReferencePhoto() {
  if (referencePhotoUrl.value) URL.revokeObjectURL(referencePhotoUrl.value)
  referencePhotoUrl.value = ''
  referencePhotoName.value = ''
}
onBeforeUnmount(clearReferencePhoto)
</script>

<template>
  <div class="view">
    <header class="topbar">
      <h2>现场影像 · {{ selectedCamera?.cameraId || '未发现摄像头' }}</h2>
      <div class="topbar-actions">
        <select v-model="selectedCameraId" class="camera-select" :disabled="!cameras.length" aria-label="选择摄像头" @change="loadCameraSnapshots">
          <option v-if="!cameras.length" value="">暂无摄像头</option>
          <option v-for="camera in cameras" :key="camera.cameraId" :value="camera.cameraId">{{ camera.cameraId }} · {{ camera.helmetId }}</option>
        </select>
        <span v-if="cameraState" class="camera-state">{{ cameraState }}</span>
        <button :disabled="cameraBusy || !selectedCamera" class="btn-primary" @click="capturePhoto">{{ cameraBusy ? '下发中…' : '手动拍照' }}</button>
      </div>
    </header>
    <section class="camera-layout">
      <article class="panel camera-snapshot-panel">
        <div class="panel-head"><div><h3>现场快照</h3><small>按时间查看、放大或交给 AI 分析</small></div><button class="link-btn danger-link" :disabled="!selectedCamera || !snapshots.length" @click="clearSnapshots">清空快照</button></div>
        <small class="hint">{{ selectedCamera ? `识别到目标时自动抓拍，或手动触发（关联 ${selectedCamera.helmetId}）` : '请先在后端配置摄像头与头盔的对应关系。' }}</small>
        <div class="camera-meta-strip"><div><span>当前摄像头</span><b>{{ selectedCamera?.cameraId || '未选择' }}</b></div><div><span>已保存快照</span><b>{{ snapshots.length }} 张</b></div><div><span>采集状态</span><b :class="selectedCamera ? 'is-ready' : ''">{{ selectedCamera ? '可采集' : '待连接' }}</b></div></div>
        <div v-if="snapshots.length" class="snapshot-grid">
          <div v-for="snapshot in snapshots.slice(0, 12)" :key="snapshot.id" class="snapshot-item">
            <a :href="imageUrl(snapshot)" target="_blank">
              <img :src="imageUrl(snapshot)" :alt="snapshot.detectionLabel || `现场照片 ${snapshot.id}`"><span>{{ formatTime(snapshot.capturedAt) }}</span><small v-if="snapshot.detectionLabel" class="snapshot-label">{{ snapshot.detectionLabel }}</small>
            </a>
            <AiActionButton kind="PHOTO" :subject-id="snapshot.id" label="AI分析照片" compact />
            <button class="snap-del" title="删除" @click="deleteSnapshot(snapshot.id, snapshot.cameraId)">×</button>
          </div>
        </div>
        <div v-else class="camera-empty"><div class="camera-empty-icon">▣</div><div><strong>{{ selectedCamera ? '尚无现场照片' : '暂无已配置摄像头' }}</strong><p>{{ selectedCamera ? '点击右上角“手动拍照”，或等待识别目标自动抓拍。' : '配置摄像头后，现场画面会在这里按时间归档。' }}</p></div></div>
        <div class="capture-flow"><span>设备在线</span><i>→</i><span>触发拍照</span><i>→</i><span>现场快照</span><i>→</i><span>AI / 人工比对</span></div>
        <div v-if="referencePhotoUrl && snapshots.length" class="compare-strip">
          <div><span>最新现场快照</span><img :src="imageUrl(snapshots[0])" alt="最新现场快照"></div>
          <div class="compare-mark">⇄</div>
          <div><span>目标参考照片</span><img :src="referencePhotoUrl" alt="目标参考照片"></div>
        </div>
      </article>
      <div class="camera-right">
      <article class="panel reference-panel">
        <div class="panel-head"><div><h3>目标照片</h3><small>上传参考图，便于人工比对现场画面</small></div><button v-if="referencePhotoUrl" type="button" class="link-btn danger-link" @click="clearReferencePhoto">移除</button></div>
        <label class="reference-upload"><input type="file" accept="image/*" @change="chooseReferencePhoto"><span>＋ 选择目标照片</span><small>仅保存在当前浏览器会话，不会覆盖现场快照</small></label>
        <div v-if="referencePhotoUrl" class="reference-preview"><img :src="referencePhotoUrl" alt="人工比对目标照片"><span>{{ referencePhotoName }}</span></div>
        <div v-else class="reference-empty"><div>◇</div><strong>暂无目标照片</strong><p>可放入失联人员、车辆或现场目标的参考图。</p></div>
        <div class="reference-use"><span>参考用途</span><div><b>失联人员</b><b>车辆</b><b>障碍物</b></div><small>目标照片仅用于当前页面的人工对比，不会覆盖现场数据。</small></div>
        <div v-if="referencePhotoUrl && snapshots.length" class="compare-hint">已具备对比条件：左侧现场快照 · 右侧目标照片</div>
      </article>
      <article class="panel detection-panel">
        <div class="panel-head"><h3>识别记录</h3><small>人/猫/狗检测 → 事件</small></div>
        <div class="alert-feed">
          <div v-for="event in detectionEvents.slice(0, 30)" :key="event.id" class="alert-item warn">
            <span>{{ formatTime(event.occurredAt) }}</span><p>{{ event.summary || '识别事件' }} · {{ deviceDisplayId(event.deviceId) }}</p>
          </div>
          <p v-if="!detectionEvents.length" class="empty">暂无识别记录（模型部署到所选摄像头后自动产生）</p>
        </div>
        <div class="detection-guide"><div class="subsection-head"><b>识别链路</b><small>目标命中后自动生成事件</small></div><div class="detection-guide-steps"><div><span>01</span><b>画面采集</b><small>摄像头上传快照</small></div><div><span>02</span><b>目标识别</b><small>按任务目标检测</small></div><div><span>03</span><b>事件确认</b><small>进入事件处置</small></div></div></div>
      </article>
      </div>
    </section>
  </div>
</template>

<style scoped>
.reference-upload{display:flex;flex-direction:column;align-items:center;justify-content:center;min-height:104px;margin-top:12px;border:1px dashed #aec3f8;border-radius:12px;background:#f7faff;color:var(--ui-blue);cursor:pointer;text-align:center}.reference-upload input{display:none}.reference-upload span{font-size:14px;font-weight:600}.reference-upload small{margin-top:6px;color:var(--ui-muted);font-size:11px}.reference-preview{margin-top:12px}.reference-preview img{display:block;width:100%;height:170px;object-fit:contain;border-radius:10px;border:1px solid var(--ui-line);background:#f7f9fc}.reference-preview span{display:block;margin-top:6px;color:var(--ui-muted);font-size:11px;overflow:hidden;text-overflow:ellipsis;white-space:nowrap}.reference-empty{display:grid;place-items:center;text-align:center;padding:24px 12px;color:var(--ui-muted)}.reference-empty div{display:grid;place-items:center;width:46px;height:46px;border-radius:15px;background:var(--ui-blue-soft);color:var(--ui-blue);font-size:25px}.reference-empty strong{margin-top:10px;color:var(--ui-text);font-size:14px}.reference-empty p{margin:5px 0 0;font-size:12px;line-height:1.5}.compare-hint{margin-top:12px;padding:9px 10px;border-radius:9px;background:#eaf8f3;color:#298366;font-size:11px}.camera-snapshot-panel{display:flex;flex-direction:column;min-height:0}.camera-snapshot-panel .snapshot-grid{flex:1;min-height:170px}.detection-panel{flex:1;display:flex;flex-direction:column;min-height:0}
.camera-meta-strip{display:grid;grid-template-columns:repeat(3,1fr);gap:8px;margin:13px 0 4px}.camera-meta-strip>div{padding:9px 10px;border:1px solid var(--ui-line);border-radius:10px;background:var(--ui-soft)}.camera-meta-strip span{display:block;color:var(--ui-muted);font-size:10px}.camera-meta-strip b{display:block;margin-top:4px;color:var(--ui-text);font-size:12px}.camera-meta-strip b.is-ready{color:#258b6d}.camera-empty{display:flex;align-items:center;gap:12px;flex:1;margin-top:12px;padding:22px 16px;border:1px dashed #d8e6f2;border-radius:11px;background:#fbfdff}.camera-empty-icon{display:grid;place-items:center;flex:0 0 42px;width:42px;height:42px;border-radius:13px;background:var(--ui-blue-soft);color:var(--ui-blue);font-size:19px}.camera-empty strong{display:block;color:var(--ui-text);font-size:14px}.camera-empty p{margin:5px 0 0;color:var(--ui-muted);font-size:12px;line-height:1.5}.capture-flow{display:flex;align-items:center;justify-content:space-between;gap:5px;margin-top:13px;padding:10px 11px;border-radius:10px;background:#f6f9ff;color:var(--ui-muted);font-size:10px}.capture-flow span{white-space:nowrap}.capture-flow i{color:#9bb7e5;font-style:normal}.snapshot-label{display:block;margin-top:4px;color:#3f74f6;font-size:10px;font-weight:700;line-height:1.35}.reference-use{margin-top:14px;padding:11px;border:1px solid var(--ui-line);border-radius:10px;background:var(--ui-soft)}.reference-use>span{display:block;color:var(--ui-muted);font-size:11px}.reference-use>div{display:flex;gap:6px;flex-wrap:wrap;margin-top:7px}.reference-use b{padding:4px 7px;border-radius:6px;background:#fff;color:#5b79a0;font-size:10px;font-weight:600}.reference-use small{display:block;margin-top:8px;color:var(--ui-muted);font-size:10px;line-height:1.4}
.detection-guide{margin-top:18px;padding:12px;border:1px solid var(--ui-line);border-radius:11px;background:var(--ui-soft)}.detection-guide-steps{display:grid;grid-template-columns:repeat(3,1fr);gap:7px;margin-top:9px}.detection-guide-steps>div{padding:9px;border-radius:9px;background:#fff;border:1px solid #e4edf8}.detection-guide-steps span{display:block;color:var(--ui-blue);font-size:10px;font-weight:700}.detection-guide-steps b{display:block;margin-top:5px;color:var(--ui-text);font-size:11px}.detection-guide-steps small{display:block;margin-top:3px;color:var(--ui-muted);font-size:10px;line-height:1.35}
.compare-strip{display:grid;grid-template-columns:minmax(0,1fr) 32px minmax(0,1fr);gap:10px;align-items:center;margin-top:16px;padding-top:14px;border-top:1px solid var(--ui-line)}.compare-strip>div:not(.compare-mark){min-width:0}.compare-strip span{display:block;margin-bottom:5px;color:var(--ui-muted);font-size:11px}.compare-strip img{display:block;width:100%;height:125px;object-fit:contain;border:1px solid var(--ui-line);border-radius:10px;background:#f7f9fc}.compare-mark{display:grid;place-items:center;width:30px;height:30px;border-radius:50%;background:var(--ui-blue-soft);color:var(--ui-blue);font-size:17px}
@media(max-width:700px){.camera-meta-strip{grid-template-columns:1fr}.capture-flow{overflow-x:auto;justify-content:flex-start}.capture-flow span{flex:0 0 auto}.detection-guide-steps{grid-template-columns:1fr}}
</style>
