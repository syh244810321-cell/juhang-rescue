<script setup>
import { computed, onMounted, onUnmounted, ref } from 'vue'
import { getSessionToken } from '../composables/useAuth.js'
import { useLiveKitCall } from '../composables/useLiveKitCall.js'
import { useAuth } from '../composables/useAuth.js'
import { demoAccounts, demoMeetings } from '../composables/demoData.js'

const call = useLiveKitCall()
const { active: inCall, error: callError } = call
const { username: currentUser } = useAuth()
const apiBase = import.meta.env.VITE_API_BASE || `${window.location.origin}/api`
const demoMode = import.meta.env.VITE_DEMO_DATA === 'true'
  && typeof window !== 'undefined'
  && new URLSearchParams(window.location.search).get('demo') === '1'
const roomWarn = ref('')
// 统一会议：不再区分参会终端类型。房间名恒为 rescue-<房间号>，网页端与 App 端使用同一房间号即可同房间入会。
const roomId=ref(''), participantName=ref('指挥员'), callType=ref('WEB_APP'), maxParticipants=ref(6), startWithMic=ref(true), startWithCamera=ref(false), copied=ref(false), requireApproval=ref(false), accounts=ref([]), accountQuery=ref(''), selectedAccounts=ref([]), joinRoomId=ref(''), joinName=ref('')
const joinStartWithCamera=ref(false), joinStartWithMic=ref(true)
const onlyOnline=ref(false)
// 已注册账号：在线优先排序，其次按账号名排列，保证列表稳定且方便优先选择在线账号
const filteredAccounts=computed(()=>{
  const q=accountQuery.value.trim().toLowerCase()
  const me=(currentUser.value||'').trim().toLowerCase()
  let list=accounts.value.filter(a=>{
    if(me && (a.username||'').trim().toLowerCase()===me) return false
    return (a.username||'').toLowerCase().includes(q)
  })
  if(onlyOnline.value) list=list.filter(a=>a.online)
  list=[...list].sort((a,b)=>{
    if(a.online!==b.online) return a.online?-1:1
    return (a.username||'').localeCompare(b.username||'')
  })
  return list.slice(0,30)
})
const onlineCount=computed(()=>{
  const me=(currentUser.value||'').trim().toLowerCase()
  return accounts.value.filter(a=>{
    if(me && (a.username||'').trim().toLowerCase()===me) return false
    return a.online
  }).length
})
const accountState=computed(()=>{
  if(!accounts.value.length) return '正在读取已注册账号…'
  const me=(currentUser.value||'').trim().toLowerCase()
  const total=accounts.value.length
  const others=accounts.value.filter(a=>!me || (a.username||'').trim().toLowerCase()!==me).length
  const online=onlineCount.value
  return `已读取 ${total} 个账号（可邀请 ${others} 个），其中 ${online} 个在线`
})
function toggleAccount(name){selectedAccounts.value=selectedAccounts.value.includes(name)?selectedAccounts.value.filter(item=>item!==name):[...selectedAccounts.value,name]}
async function loadAccounts(){if(demoMode){accounts.value=demoAccounts.map(item=>({...item}));return}try{const response=await fetch(`${apiBase}/auth/accounts`,{headers:{Authorization:`Bearer ${getSessionToken()}`}});if(!response.ok)throw new Error();const data=await response.json();accounts.value=Array.isArray(data)?data.map(item=>typeof item==='string'?{username:item,online:false}:{username:item.username,online:Boolean(item.online)}):[];const me=(currentUser.value||'').trim().toLowerCase();if(me){selectedAccounts.value=selectedAccounts.value.filter(name=>name.trim().toLowerCase()!==me)}}catch{}}
let accountTimer=null
function startCall(){roomWarn.value='';const rid=roomId.value.trim().replace(/[^A-Za-z0-9_-]/g,'').slice(0,64);if(!rid){roomWarn.value='房间号只能包含字母、数字、短横(-)和下划线(_)，不支持中文';return}const name=participantName.value.trim().slice(0,24)||'指挥员';call.startCall({apiBase,sessionToken:getSessionToken(),roomId:rid,callType:callType.value,clientType:'web',participantName:name,maxParticipants:maxParticipants.value,startWithMic:startWithMic.value,startWithCamera:startWithCamera.value,invitedUsers:selectedAccounts.value,requireApproval:requireApproval.value,createMeeting:true})}
function joinCall(){const rid=joinRoomId.value.trim().replace(/[^A-Za-z0-9_-]/g,'').slice(0,64);if(!rid){joinRoomId.value='';return}const name=joinName.value.trim().slice(0,24)||currentUser.value||'参会者';call.startCall({apiBase,sessionToken:getSessionToken(),roomId:rid,callType:callType.value,clientType:'web',participantName:name,maxParticipants:6,startWithMic:joinStartWithMic.value,startWithCamera:joinStartWithCamera.value,invitedUsers:[],requireApproval:false,createMeeting:false})}
function copyRoom(){const task=navigator.clipboard?.writeText(roomId.value);if(!task)return;task.then(()=>{copied.value=true;setTimeout(()=>{copied.value=false},1800)}).catch(()=>{})}

// ---------- 会议记录 ----------
const meetings = ref([])
const meetingsLoading = ref(false)
const meetingsError = ref('')
const expandedMeetingId = ref(null)
const currentPage = ref(1)
const pageSize = ref(8)
const totalPages = computed(() => Math.ceil((meetings.value?.length || 0) / pageSize.value) || 1)
const paginatedMeetings = computed(() => {
  const start = (currentPage.value - 1) * pageSize.value
  return meetings.value.slice(start, start + pageSize.value)
})
function goPage(page) {
  if (page < 1 || page > totalPages.value) return
  currentPage.value = page
}
function statusLabel(s) {
  if (s === 1) return '进行中'
  if (s === 2) return '已结束'
  if (s === 0) return '未开始'
  return '未知'
}
function formatMeetingTime(iso) {
  if (!iso) return '—'
  const d = new Date(iso)
  if (Number.isNaN(d.getTime())) return iso
  const p = n => String(n).padStart(2, '0')
  return `${d.getFullYear()}-${p(d.getMonth() + 1)}-${p(d.getDate())} ${p(d.getHours())}:${p(d.getMinutes())}`
}
async function loadMeetings() {
  meetingsLoading.value = true
  meetingsError.value = ''
  if (demoMode) {
    meetings.value = demoMeetings.map(item => ({ ...item }))
    currentPage.value = 1
    meetingsLoading.value = false
    return
  }
  try {
    const token = getSessionToken()
    const res = await fetch(`${apiBase}/livekit/meeting/list`, { headers: token ? { Authorization: `Bearer ${token}` } : {} })
    if (!res.ok) throw new Error(`请求失败（${res.status}）`)
    const data = await res.json()
    meetings.value = Array.isArray(data) ? data : []
    currentPage.value = 1
  } catch (e) {
    meetingsError.value = e?.message || '加载会议记录失败'
  } finally {
    meetingsLoading.value = false
  }
}
function toggleMeeting(id) {
  expandedMeetingId.value = expandedMeetingId.value === id ? null : id
}
onMounted(() => {
  loadAccounts()
  loadMeetings()
  // 定期刷新账号在线状态，保持绿/红点实时准确
  accountTimer = setInterval(() => { if (document.visibilityState === 'visible') loadAccounts() }, 15000)
})
onUnmounted(() => { if (accountTimer) { clearInterval(accountTimer); accountTimer = null } })
</script>
<template>
  <div class="view calls-view">
    <header class="topbar"><div><h2>创建会议</h2><small>先配置会议、成员和权限，再进入房间</small></div><span class="studio-status"><i></i>账号体系已接入</span></header>
    <div class="studio-body">
      <div class="studio-main">
        <section class="create-section">
          <div class="section-title"><div><span class="eyebrow">创建会议</span><h3>创建会议房间</h3><p>填写房间号与成员即可。网页端与 App 端使用同一房间号就能同时进入同一个房间，无需选择终端类型。</p></div><span class="shield">主持人：{{ currentUser || participantName || '当前账号' }}</span></div>
          <div class="form-grid"><label>房间号<input v-model="roomId" maxlength="64" placeholder="如 command-center"/><small :class="{warn:!roomId.trim()||roomWarn}">{{ roomWarn || (roomId.trim() ? '相同房间号即可互联' : '请输入房间号') }}</small></label><label>我的名称<input v-model="participantName" maxlength="24" placeholder="如 指挥员"/><small>显示在参会者列表</small></label><label>人数上限<select v-model.number="maxParticipants"><option v-for="num in [2,4,6,8,12]" :key="num" :value="num">{{num}} 人</option><option :value="0">不限</option></select><small>创建房间时同步限制容量</small></label></div>
          <div class="member-box">
  <div class="member-header">
    <span class="eyebrow">账号成员</span>
    <h3>从已注册账号中选择</h3>
    <p>勾选参与者，不再手动输入账号；未受邀账号无法获得入会令牌。绿点表示当前在线，红点表示离线，在线账号排在前方优先选择。</p>
  </div>
  <div class="member-body">
    <div class="member-left">
      <input v-model="accountQuery" class="account-search" placeholder="搜索账号…"/>
      <div v-if="selectedAccounts.length" class="selected-chips">
        <button v-for="name in selectedAccounts" :key="name" type="button" class="account-chip selected" @click="toggleAccount(name)">
          <span class="ac-tick">✓</span>
          <span class="ac-name">{{name}}</span>
        </button>
      </div>
      <div class="media-pref member-media">
        <div class="section-title compact"><div><span class="eyebrow">入会设备</span><h3>进入会议前选择设备</h3><p>默认是否开启摄像头与麦克风，入会后仍可切换。</p></div></div>
        <div class="media-row">
          <label class="media-switch"><input type="checkbox" v-model="startWithCamera"/><span class="media-ico">CAM</span><span>开启摄像头</span></label>
          <label class="media-switch"><input type="checkbox" v-model="startWithMic"/><span class="media-ico">MIC</span><span>开启麦克风</span></label>
        </div>
      </div>
      <div class="create-actions compact">
        <button type="button" class="primary-action" :disabled="inCall || !roomId.trim()" @click="startCall">{{ inCall ? '已在会议中' : (roomId.trim() ? '创建并进入' : '请先输入房间号') }} <span>→</span></button>
        <button type="button" class="copy-room" @click="copyRoom">{{ copied ? '已复制' : '复制房间号' }}</button>
      </div>
    </div>
    <div class="member-right">
      <div class="account-list-header">成员账号</div>
      <div class="account-filter-row">
        <label class="only-online"><input v-model="onlyOnline" type="checkbox"/><span>仅看在线</span></label>
        <small class="account-state">{{accountState}}</small>
      </div>
      <div class="account-list-rows">
        <button v-for="acc in filteredAccounts" :key="acc.username" type="button" :class="['account-row',{selected:selectedAccounts.includes(acc.username)}]" @click="toggleAccount(acc.username)">
          <i class="ac-dot" :class="acc.online?'on':'off'"></i>
          <span class="account-row-name">{{acc.username}}</span>
          <span class="account-row-check">{{selectedAccounts.includes(acc.username)?'✓':'+'}}</span>
        </button>
        <span v-if="!filteredAccounts.length" class="account-empty">暂无可选账号</span>
      </div>
      <div class="selected-summary">已选择 {{selectedAccounts.length}} 个账号 <button v-if="selectedAccounts.length" type="button" @click="selectedAccounts=[]">清空选择</button></div>
      <label class="approval-row"><input v-model="requireApproval" type="checkbox"/><span><b>仅允许受邀账号入会</b><small>建议开启，避免房间号泄露后被无关人员加入</small></span></label>
    </div>
  </div>
</div>
        </section>
        <section class="join-section">
          <div class="section-title"><div><span class="eyebrow">快速加入</span><h3>加入已有会议</h3><p>输入主持人分享的房间号，直接进入同一房间。</p></div></div>
          <div class="join-fields"><label class="join-field">房间号<input v-model="joinRoomId" maxlength="64" placeholder="如 command-center"/></label><label class="join-field">我的名称<input v-model="joinName" maxlength="24" placeholder="如 张三"/></label><button type="button" class="join-action" :disabled="inCall" @click="joinCall">{{ inCall ? '已在会议中' : '加入会议 →' }}</button></div>
          <div class="media-pref join-media">
            <div class="section-title compact"><div><span class="eyebrow">入会设备</span><h3>加入会议前选择设备</h3><p>入会瞬间是否默认开启摄像头与麦克风，入会后仍可随时切换。</p></div></div>
            <div class="media-row">
              <label class="media-switch"><input type="checkbox" v-model="joinStartWithCamera"/><span class="media-ico">CAM</span><span>开启摄像头</span></label>
              <label class="media-switch"><input type="checkbox" v-model="joinStartWithMic"/><span class="media-ico">MIC</span><span>开启麦克风</span></label>
            </div>
          </div>
          <p v-if="callError" class="call-error">{{ callError }}</p>
        </section>
      </div>
      <aside class="meeting-sidebar">
        <header><div><small>MEETING LOG</small><h3>会议记录</h3></div><button type="button" class="text-action" @click="loadMeetings">刷新 ›</button></header>
        <div v-if="meetingsLoading" class="meeting-empty">加载中…</div>
        <div v-else-if="meetingsError" class="meeting-empty">{{ meetingsError }}</div>
        <div v-else-if="!meetings.length" class="meeting-empty">暂无会议记录</div>
        <div v-else class="meeting-list">
          <div v-for="m in paginatedMeetings" :key="m.id" class="meeting-item" :class="{ open: expandedMeetingId === m.id }">
            <button type="button" class="meeting-row" @click="toggleMeeting(m.id)">
              <span class="meeting-name">{{ m.topic || ('会议-' + (m.roomId || '')) }}</span>
              <span class="meeting-meta"><em :class="['meeting-status', 's' + (m.status || 0)]">{{ statusLabel(m.status) }}</em><time>{{ formatMeetingTime(m.startedAt) }}</time></span>
              <i class="meeting-caret"></i>
            </button>
            <div v-if="expandedMeetingId === m.id" class="meeting-detail">
              <div><label>会议名称</label><span>{{ m.topic || '—' }}</span></div>
              <div><label>房间号</label><span>{{ m.roomId || '—' }}</span></div>
              <div><label>创建人</label><span>{{ m.host || '—' }}</span></div>
              <div><label>开始时间</label><span>{{ formatMeetingTime(m.startedAt) }}</span></div>
              <div><label>结束时间</label><span>{{ formatMeetingTime(m.endedAt) }}</span></div>
              <div><label>参与人数</label><span>{{ m.participantCount || '—' }}</span></div>
              <div><label>参与人</label><span>{{ m.participants || '—' }}</span></div>
              <div><label>状态</label><span>{{ statusLabel(m.status) }}</span></div>
              <div v-if="m.remark" class="meeting-remark"><label>备注</label><span>{{ m.remark }}</span></div>
            </div>
          </div>
        </div>
        <div v-if="totalPages > 1" class="meeting-pager">
          <button type="button" :disabled="currentPage === 1" @click="goPage(currentPage - 1)">上一页</button>
          <span class="pager-pages">
            <button v-for="p in totalPages" :key="p" type="button" :class="{ active: currentPage === p }" @click="goPage(p)">{{ p }}</button>
          </span>
          <button type="button" :disabled="currentPage === totalPages" @click="goPage(currentPage + 1)">下一页</button>
        </div>
      </aside>
    </div>
  </div>
</template>
<style scoped>
.calls-view{background:var(--ui-bg);color:#18283a}.studio-status{display:flex;align-items:center;gap:7px;color:#176b55;font-size:12px;font-weight:700}.studio-status i{width:8px;height:8px;border-radius:50%;background:#1fb981}.studio-body{display:grid;grid-template-columns:minmax(0,1fr) 320px;gap:16px;padding:24px;overflow:auto;align-items:start}.studio-main{display:flex;flex-direction:column;gap:16px;min-width:0}.meeting-sidebar{position:sticky;top:24px;min-height:0;max-height:calc(100vh - 180px);display:flex;flex-direction:column;border:1px solid #dfe7ef;border-radius:16px;background:#fff;box-shadow:0 8px 24px #173c5b0b;padding:18px 16px;overflow:hidden}.meeting-sidebar header{display:flex;justify-content:space-between;align-items:flex-start;gap:12px;margin-bottom:10px}.meeting-sidebar small{display:block;color:#52708b;font-size:9px;font-weight:800;letter-spacing:.12em}.meeting-sidebar h3{margin:5px 0 0;font-size:16px;color:#192f43}.meeting-empty{margin:auto 0;padding:24px 0;text-align:center;color:#8b98ac;font-size:13px}.meeting-list{display:flex;flex-direction:column;gap:8px;overflow:auto;padding-right:4px;margin-right:-4px;flex:1;min-height:0}.meeting-item{border:1px solid #e2eaf3;border-radius:11px;background:#fbfcfd;overflow:hidden}.meeting-item.open{border-color:#9cc4f2;box-shadow:0 6px 16px rgba(37,117,170,.08)}.meeting-row{display:flex;align-items:center;gap:10px;width:100%;padding:10px 12px;border:0;background:transparent;cursor:pointer;text-align:left;font:inherit;color:inherit}.meeting-row:hover{background:rgba(47,115,232,.05)}.meeting-name{flex:1;min-width:0;font-size:13px;font-weight:600;color:#1d2c49;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}.meeting-meta{display:flex;align-items:center;gap:8px;flex:none}.meeting-meta time{color:#8b98ac;font:600 10px ui-monospace,"Cascadia Mono",monospace;white-space:nowrap}.meeting-status{padding:2px 7px;border-radius:999px;font-size:10px;font-weight:700;white-space:nowrap}.meeting-status.s1{background:rgba(67,185,143,.16);color:#2f8f6b}.meeting-status.s2{background:rgba(150,165,185,.18);color:#5a6b85}.meeting-status.s0{background:rgba(240,173,71,.18);color:#a9762a}.meeting-caret{flex:none;width:7px;height:7px;border-right:2px solid #8b98ac;border-bottom:2px solid #8b98ac;transform:rotate(45deg);transition:transform .2s;margin-left:2px}.meeting-item.open .meeting-caret{transform:rotate(-135deg)}.meeting-detail{display:grid;grid-template-columns:auto 1fr;gap:7px 14px;padding:4px 14px 14px;border-top:1px solid #e2eaf3}.meeting-detail label{color:#8b98ac;font-size:11px;white-space:nowrap}.meeting-detail span{color:#2c3e5c;font-size:12px;word-break:break-word}.meeting-detail .meeting-remark{grid-column:1/-1}.text-action{padding:0;border:0;background:transparent;color:#2f73e8;font-size:11px;font-weight:700;cursor:pointer}.text-action:hover{text-decoration:underline}.create-section,.join-section{border:1px solid #dfe7ef;border-radius:16px;background:#fff;box-shadow:0 8px 24px #173c5b0b;padding:24px}.section-title{display:flex;justify-content:space-between;gap:16px}.section-title h3,.member-box h3{margin:8px 0 5px;font-size:20px;color:#192f43}.section-title p,.member-box p{margin:0;color:#5d7285;font-size:12px;line-height:1.6}.eyebrow{display:block;color:#52708b;font-size:10px;font-weight:800;letter-spacing:.12em}.shield{height:max-content;padding:7px 10px;border-radius:99px;background:#e9f8f1;color:#167153;font-size:11px;font-weight:700}.form-grid{display:grid;grid-template-columns:1fr 1fr 170px;gap:14px;margin-top:18px}.form-grid label{display:grid;gap:7px;color:#314b63;font-size:12px;font-weight:700}.form-grid input,.form-grid select,.account-search{width:100%;box-sizing:border-box;padding:11px 12px;border:1px solid #ccd9e4;border-radius:9px;background:#fbfcfd;color:#172c40;font-size:13px}.form-grid input:focus,.form-grid select:focus,.account-search:focus{outline:none;border-color:#2f73e8}.form-grid small{color:#68839b;font-size:11px}.media-pref{margin-top:22px;padding:18px 20px;border-radius:12px;background:#f8fafc;border:1px solid #eef2f6}.media-pref.member-media{margin-top:0;padding:12px;background:#fff;border:1px solid #e2eaf3;border-radius:10px}.media-pref.member-media .section-title.compact{margin-bottom:8px}.media-pref.member-media .section-title.compact .eyebrow{font-size:10px;color:#52708b}.media-pref.member-media .section-title.compact h3{font-size:13px;color:#192f43;margin:2px 0 0}.media-pref.member-media .section-title.compact p{font-size:11px;color:#5a6f85;margin:4px 0 0;line-height:1.4}.member-left .media-row{display:flex;flex-direction:column;gap:8px;margin-top:0}.member-left .media-switch{padding:8px 10px;font-size:12px}.member-left .media-ico{min-width:30px;height:20px;font-size:9px}.media-pref.join-media{margin-top:14px;padding:14px 16px;background:#fff;border:1px solid #e2eaf3}.media-pref.join-media .section-title.compact{margin-bottom:8px}.media-pref.join-media .section-title.compact .eyebrow{font-size:10px;color:#52708b}.media-pref.join-media .section-title.compact h3{font-size:14px;color:#192f43;margin:2px 0 0}.media-pref.join-media .section-title.compact p{font-size:12px;color:#5a6f85;margin:4px 0 0;line-height:1.4}.media-row{display:flex;flex-wrap:wrap;gap:12px;margin-top:14px}.media-switch{display:flex;align-items:center;gap:10px;padding:10px 14px;border:1px solid #ccd9e4;border-radius:10px;background:#fff;cursor:pointer;color:#314b63;font-size:13px;font-weight:600}.media-switch input{width:16px;height:16px;accent-color:#2f73e8;cursor:pointer}.media-ico{display:grid;place-items:center;min-width:34px;height:22px;padding:0 6px;border-radius:6px;background:#eef3fb;color:#2f73e8;font-size:10px;font-weight:800;letter-spacing:.04em}.member-box{margin-top:22px;padding:20px;border-radius:12px;background:#f8fafc}.member-box h3{margin-top:2px}.account-search{margin:14px 0 8px}.account-state{display:block;margin-bottom:10px;color:#68839b;font-size:11px}.account-list{display:flex;flex-wrap:wrap;gap:8px}.account-chip{display:flex;align-items:center;gap:6px;padding:6px 10px;border:1px solid #ccd9e4;border-radius:99px;background:#fff;color:#314b63;font-size:12px;cursor:pointer}.account-chip.selected{border-color:#2f73e8;background:#f0f5ff;color:#1a4db3}.account-chip span{display:grid;place-items:center;width:16px;height:16px;border-radius:50%;background:#e0e7ef;color:#314b63;font-size:10px;font-weight:700}.account-chip.selected span{background:#2f73e8;color:#fff}.account-empty{color:#8aa0b3;font-size:12px}.selected-summary{display:flex;align-items:center;gap:10px;margin-top:12px;color:#314b63;font-size:12px}.selected-summary button{padding:4px 10px;border:1px solid #ccd9e4;border-radius:6px;background:#fff;color:#314b63;font-size:11px;cursor:pointer}.approval-row{display:flex;align-items:flex-start;gap:10px;margin-top:16px;color:#314b63;font-size:12px;cursor:pointer}.approval-row input{margin-top:2px}.approval-row b{display:block}.approval-row small{color:#68839b;font-size:11px}.create-actions{display:grid;grid-template-columns:1fr auto;gap:12px;align-items:center;margin-top:22px}.create-actions.compact{margin-top:12px;gap:8px}.create-actions.compact .primary-action{padding:9px 14px;font-size:13px;border-radius:9px}.create-actions.compact .copy-room{padding:9px 14px;font-size:12px;border-radius:9px;grid-column:auto}.primary-action{padding:12px 16px;border:none;border-radius:10px;background:#2f73e8;color:#fff;font-size:14px;font-weight:700;cursor:pointer;display:flex;align-items:center;justify-content:center;gap:8px}.primary-action:hover:not(:disabled){background:#225fc6}.copy-room{padding:12px 16px;border:1px solid #ccd9e4;border-radius:10px;background:#fff;color:#314b63;font-size:13px;font-weight:700;cursor:pointer;white-space:nowrap}.copy-room:hover{background:#f5f8fb}.join-fields{display:grid;grid-template-columns:1fr 1fr auto;gap:14px;align-items:end;margin-top:18px}.join-field{display:grid;gap:6px;color:#314b63;font-size:12px;font-weight:700}.join-field input{width:100%;box-sizing:border-box;padding:11px 12px;border:1px solid #ccd9e4;border-radius:9px;background:#fbfcfd;color:#172c40;font-size:13px}.join-field input:focus{outline:none;border-color:#2f73e8}.join-action{padding:11px 18px;border:none;border-radius:10px;background:#2f73e8;color:#fff;font-size:13px;font-weight:700;cursor:pointer;white-space:nowrap}.join-action:hover{background:#225fc6}.primary-action:disabled,.join-action:disabled{opacity:.55;cursor:not-allowed;background:#9aa8bc}.form-grid small.warn{color:#d6452f;font-weight:700}.call-error{margin:8px 0 0;padding:10px 12px;border-radius:9px;background:#fdecea;color:#c0392b;font-size:12px;line-height:1.5}@media(max-width:900px){.form-grid{grid-template-columns:1fr 1fr}.join-fields{grid-template-columns:1fr 1fr}.join-action{grid-column:1/-1}}@media(max-width:700px){.form-grid{grid-template-columns:1fr}.create-actions{grid-template-columns:1fr}.copy-room{grid-column:1/-1}.join-fields{grid-template-columns:1fr}}
.account-filter-row{display:flex;align-items:center;gap:12px;margin:8px 0 4px}.only-online{display:inline-flex;align-items:center;gap:6px;font-size:12px;color:#3a5169;cursor:pointer;user-select:none}.only-online input{width:14px;height:14px;accent-color:#1fb981;cursor:pointer}.account-state{color:#7e8da0;font-size:12px}.ac-dot{display:inline-block;width:9px;height:9px;border-radius:50%;flex:none;box-shadow:0 0 0 2px #fff}.ac-dot.on{background:#1fb981;box-shadow:0 0 0 2px #fff,0 0 6px rgba(31,185,129,.7)}.ac-dot.off{background:#e5484d}.account-chip{display:inline-flex;flex-shrink:0;align-items:center;gap:8px;padding:5px 10px;border-radius:999px;border:1px solid #e2eaf3;background:#fff;cursor:pointer;transition:.15s;width:max-content}.account-chip:hover{border-color:#2f73e8;background:#f0f6ff}.account-chip.selected{border-color:#2f73e8;background:#eef4ff}.account-chip .ac-name{display:inline-block;font-size:13px;font-weight:600;color:#1d2c49;text-align:left;white-space:nowrap;min-width:max-content;padding:1px 4px;border:1px dashed rgba(47,115,232,.4);border-radius:4px}.account-chip .ac-tick{display:inline-grid;place-items:center;width:16px;height:16px;border-radius:50%;background:#e7eef6;color:#5b6b7e;font-size:11px;font-weight:700;flex:none}.account-chip.selected .ac-tick{background:#2f73e8;color:#fff}
@media(max-width:1120px){.studio-body{grid-template-columns:minmax(0,1fr)}.meeting-sidebar{position:static;max-height:none;margin-top:0}}
.meeting-pager{display:flex;align-items:center;justify-content:space-between;gap:8px;margin-top:10px;padding-top:10px;border-top:1px solid #e8eef5;flex:none}.meeting-pager button{appearance:none;border:1px solid #d4dde8;border-radius:8px;background:#fff;color:#385575;font-size:12px;font-weight:600;padding:6px 10px;cursor:pointer;transition:.15s}.meeting-pager button:hover:not(:disabled){background:#f0f6ff;border-color:#2f73e8;color:#2f73e8}.meeting-pager button:disabled{opacity:.45;cursor:not-allowed}.pager-pages{display:flex;align-items:center;gap:5px;flex-wrap:wrap;justify-content:center}.pager-pages button{min-width:28px;padding:6px 8px}.pager-pages button.active{background:#2f73e8;border-color:#2f73e8;color:#fff}

.member-header{margin-bottom:12px}
.member-body{display:grid;grid-template-columns:minmax(0,1fr) 240px;gap:18px;align-items:start}
.member-left{display:flex;flex-direction:column;gap:10px}
.member-left .account-search{width:300px;box-sizing:border-box;padding:10px 12px;border:1px solid #ccd9e4;border-radius:9px;background:#fbfcfd;color:#172c40;font-size:14px}
.member-left .account-search:focus{outline:none;border-color:#2f73e8}
.selected-chips{display:flex;flex-wrap:wrap;gap:8px;margin-top:4px}
.member-right{display:flex;flex-direction:column;border:1px solid #e2eaf3;border-radius:10px;background:#fff;overflow:hidden;margin-top:-75px;position:relative;z-index:1}
.account-list-header{padding:10px 12px;border-bottom:1px solid #e8eef5;background:#f8fafc;color:#3a5169;font-size:13px;font-weight:700}
.member-right .account-filter-row{display:flex;align-items:center;gap:12px;padding:8px 12px;border-bottom:1px solid #e8eef5;margin:0}
.member-right .account-state{margin-left:auto;color:#68839b;font-size:12px}
.account-list-rows{height:340px;overflow:auto;padding:6px}
.member-right .selected-summary{display:flex;align-items:center;gap:10px;padding:10px 12px;border-top:1px solid #e8eef5;margin:0;color:#314b63;font-size:12px}
.member-right .approval-row{display:flex;align-items:flex-start;gap:10px;padding:10px 12px;border-top:1px solid #e8eef5;margin:0;color:#314b63;font-size:12px;cursor:pointer}
.account-row{display:flex;align-items:center;gap:10px;width:100%;padding:9px 10px;border:0;border-radius:8px;background:transparent;color:#1d2c49;font-size:14px;font-weight:600;cursor:pointer;text-align:left;transition:.15s}
.account-row:hover{background:#f0f6ff}
.account-row.selected{background:#eef4ff}
.account-row .account-row-name{flex:1;min-width:0;overflow:hidden;text-overflow:ellipsis;white-space:nowrap}
.account-row-check{display:inline-grid;place-items:center;width:20px;height:20px;border-radius:50%;background:#e7eef6;color:#5b6b7e;font-size:12px;font-weight:700;flex:none}
.account-row.selected .account-row-check{background:#2f73e8;color:#fff}
.account-empty{display:block;padding:20px 0;text-align:center;color:#8b98ac;font-size:13px}
@media(max-width:900px){.member-body{grid-template-columns:minmax(0,1fr)}.member-right{max-height:none}}
.join-media{margin-top:18px}

</style>
