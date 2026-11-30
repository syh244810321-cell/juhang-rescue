<script setup>
import { ref } from 'vue'
import { useRescue } from '../composables/useRescue.js'

const { rescueTasks, finishRescueTask, deleteRescueTask, refresh, formatTime, deviceTypeFromId, deviceTypeLabel, targetLabelMap, deviceDisplayId } = useRescue()

// 后端 detectTargets 为逗号分隔字符串(person,cat,dog)，转成中文标签显示。
function detectLabels(value) {
  if (!value) return ''
  return value.split(',').map(k => (targetLabelMap[k.trim()] || k.trim())).filter(Boolean).join('、')
}
// 简报字段有值才展示，否则显示占位，避免卡片看起来缺数据。
function briefText(value) { return value ? value : '未填写' }
// 设备展示：类型标签 + 设备ID
function deviceLabel(id) { return `${deviceTypeLabel(deviceTypeFromId(id))} · ${deviceDisplayId(id)}` }

const pendingDelete = ref(null)

async function onFinish(task) {
  if (task.status !== 'IN_PROGRESS') return
  try { await finishRescueTask(task.id); await refresh() } catch (e) { /* 忽略 */ }
}
function askDelete(task) { pendingDelete.value = task }
function cancelDelete() { pendingDelete.value = null }
async function confirmDelete() {
  const t = pendingDelete.value
  pendingDelete.value = null
  if (!t) return
  try { await deleteRescueTask(t.id); await refresh() } catch (e) {}
}
</script>

<template>
  <div class="view">
    <header class="topbar">
      <h2>搜救任务</h2>
      <small>下发救援地点时自动生成 · 含任务简报 · 可标记搜救结束或删除记录</small>
    </header>
    <section class="rt-list">
      <p v-if="!rescueTasks.length" class="empty">暂无搜救任务。在「任务管理」中填写简报并发送救援地点后，这里会自动生成一条记录（开始时间 = 下发时刻）。</p>
      <article v-for="t in rescueTasks" :key="t.id" class="rt-card" :class="{ 'rt-finished': t.status === 'FINISHED' }">
        <div class="rt-head">
          <b>{{ t.locationName || '未命名地点' }}</b>
          <span class="rt-status" :class="t.status === 'FINISHED' ? 'rt-done' : 'rt-doing'">{{ t.status === 'FINISHED' ? '已结束' : '进行中' }}</span>
        </div>
        <div class="rt-meta">
          <span><i>设备</i>{{ deviceLabel(t.deviceId) }}</span>
          <span v-if="t.locationAddress"><i>地址</i>{{ t.locationAddress }}</span>
        </div>
        <!-- 任务简报：下发时写入，便于回看任务背景 -->
        <div class="rt-brief">
          <div class="rt-brief-row"><i>任务类型</i><span>{{ briefText(t.missionType) }}</span></div>
          <div class="rt-brief-row"><i>任务名称</i><span>{{ briefText(t.scenario) }}</span></div>
          <div v-if="t.constraints" class="rt-brief-row"><i>约束</i><span>{{ t.constraints }}</span></div>
          <div v-if="detectLabels(t.detectTargets)" class="rt-brief-row"><i>识别目标</i><span>{{ detectLabels(t.detectTargets) }}</span></div>
        </div>
        <div class="rt-time">
          <span><i>开始</i>{{ formatTime(t.startTime) }}</span>
          <span><i>结束</i>{{ t.endTime ? formatTime(t.endTime) : '—' }}</span>
        </div>
        <div class="rt-ops">
          <button v-if="t.status === 'IN_PROGRESS'" class="rt-finish" type="button" @click="onFinish(t)">搜救结束</button>
          <button class="rt-del" type="button" @click="askDelete(t)">删除记录</button>
        </div>
      </article>
    </section>

    <!-- 删除确认弹窗 -->
    <div v-if="pendingDelete" class="rt-mask" @click.self="cancelDelete">
      <div class="rt-modal">
        <h3>确认删除</h3>
        <p>确定要删除这条搜救任务记录吗？此操作不可恢复。</p>
        <p class="rt-modal-target"><b>{{ pendingDelete.locationName || '未命名地点' }}</b><br><small>{{ formatTime(pendingDelete.startTime) }}</small></p>
        <div class="rt-modal-ops">
          <button class="rt-cancel" type="button" @click="cancelDelete">取消</button>
          <button class="rt-confirm" type="button" @click="confirmDelete">确认删除</button>
        </div>
      </div>
    </div>
  </div>
</template>

<style scoped>
.rt-list{display:flex;flex-direction:column;gap:12px;padding:18px;overflow:auto;background:var(--ui-bg)}
.rt-card{background:#fff;border:1px solid var(--ui-line);border-left:4px solid var(--ui-blue);border-radius:14px;padding:14px 16px;box-shadow:0 7px 24px rgba(42,70,112,.055)}
.rt-card.rt-finished{border-left-color:#b9c4d2;opacity:.82}
.rt-head{display:flex;justify-content:space-between;align-items:center;gap:10px}
.rt-head b{color:var(--ui-text);font-size:15px}
.rt-status{font-size:11px;padding:2px 10px;border-radius:10px}
.rt-doing{background:var(--ui-blue-soft);color:var(--ui-blue)}
.rt-done{background:#eaf8f3;color:#298366}
.rt-meta{display:flex;flex-wrap:wrap;gap:6px 18px;margin-top:8px}
.rt-meta span{font-size:12px;color:var(--ui-muted)}
.rt-meta i{color:#8795aa;font-style:normal;margin-right:6px}
.rt-brief{margin-top:10px;padding:10px 12px;background:var(--ui-soft);border:1px solid var(--ui-line);border-radius:10px;display:flex;flex-direction:column;gap:5px}
.rt-brief-row{display:flex;gap:10px;font-size:12px;line-height:1.5}
.rt-brief-row i{color:#6f7f97;font-style:normal;min-width:56px;flex-shrink:0}
.rt-brief-row span{color:var(--ui-text);word-break:break-all}
.rt-time{display:flex;flex-wrap:wrap;gap:6px 18px;margin-top:10px}
.rt-time span{font-size:12px;color:#718097}
.rt-time i{color:#8795aa;font-style:normal;margin-right:6px}
.rt-ops{display:flex;gap:8px;margin-top:12px}
.rt-ops button{border:0;border-radius:10px;padding:8px 16px;cursor:pointer;font-size:13px;font-weight:600}
.rt-finish{background:var(--ui-blue);color:#fff}
.rt-finish:hover{filter:brightness(1.05)}
.rt-del{background:#e46b7d;color:#fff}
.rt-del:hover{filter:brightness(1.05)}
.rt-mask{position:fixed;inset:0;z-index:200;background:rgba(20,30,45,.45);display:grid;place-items:center;backdrop-filter:blur(2px)}
.rt-modal{width:min(360px,92vw);background:#fff;border:1px solid var(--ui-line);border-radius:16px;padding:20px 22px;box-shadow:0 18px 40px rgba(42,62,97,.18)}
.rt-modal h3{margin:0 0 10px;color:#d9534f;font-size:16px}
.rt-modal p{margin:6px 0;font-size:13px;color:#43536b}
.rt-modal-target{margin-top:10px;padding:8px 10px;background:var(--ui-soft);border-radius:10px}
.rt-modal-target b{color:var(--ui-text);font-size:14px}
.rt-modal-target small{color:var(--ui-muted)}
.rt-modal-ops{display:flex;justify-content:flex-end;gap:10px;margin-top:16px}
.rt-modal-ops button{border:0;border-radius:10px;padding:8px 16px;cursor:pointer;font-size:13px;font-weight:600}
.rt-cancel{background:var(--ui-soft);color:#5f6f86}
.rt-cancel:hover{background:#eef2f8}
.rt-confirm{background:#e26779;color:#fff}
.rt-confirm:hover{filter:brightness(1.05)}
</style>
