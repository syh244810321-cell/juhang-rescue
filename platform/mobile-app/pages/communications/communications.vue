<script setup>
import { computed,onMounted,onUnmounted,ref } from 'vue'
import { request } from '../../utils/request.js'
import { readCache, writeCache } from '../../utils/cache.js'
const messages=ref([]),devices=ref([]),draft=ref({deviceId:'',content:''}),sending=ref(false),draftNotice=ref('')
const myName=ref(''),peers=ref([]),peersState=ref('')
let timer
const deviceOptions=computed(()=>[...new Set(devices.value.map(item=>item.deviceId))])
const feed=computed(()=>[...messages.value].reverse())
const templates=['请报告当前位置与身体状态','保持原地等待支援，注意安全','确认收到后回复或按 SOS','开启警示灯并保持通讯']
function delivery(value){return({QUEUED:'队列中',PUBLISHED:'已下发',PLAYED:'设备已播报',FAILED:'发送失败'})[value]||value||'处理中'}
function time(value){return value?new Date(value).toLocaleString([],{month:'numeric',day:'numeric',hour:'2-digit',minute:'2-digit'}):''}
async function refresh(){try{const[list,latest]=await Promise.all([request('/guidance'),request('/devices/latest')]);messages.value=list;devices.value=latest;if(!deviceOptions.value.includes(draft.value.deviceId))draft.value.deviceId=deviceOptions.value[0]||''}catch(e){}}
async function send(){if(!draft.value.deviceId)return uni.showToast({title:'请选择目标设备',icon:'none'});if(!draft.value.content.trim())return uni.showToast({title:'请输入指导内容',icon:'none'});sending.value=true;try{await request('/guidance','POST',draft.value);draft.value.content='';await refresh();uni.showToast({title:'指导已发送',icon:'success'})}catch(e){}finally{sending.value=false}}
function startCall(){uni.navigateTo({url:'/pages/live-setup/live-setup?tab=create'})}
// 列出可视频通话的注册队友（排除自己），数据来自 /auth/me + /auth/accounts
async function loadPeers(){
  try{
    peersState.value='读取队友中…'
    const[me,list]=await Promise.all([request('/auth/me'),request('/auth/accounts')])
    myName.value=me&&(me.username||me.displayName)||''
    const meName=myName.value.trim().toLowerCase()
    // 后端现在返回 {username, online} 对象数组；兼容旧版字符串数组
    const normalized=Array.isArray(list)?list.map(item=>typeof item==='string'
      ?{username:item,online:false}
      :{username:(item.username||'').toString(),online:Boolean(item.online)}):[]
    peers.value=normalized.filter(acc=>acc.username && acc.username.trim().toLowerCase()!==meName)
    peersState.value=peers.value.length?peers.value.length+' 位队友可呼叫':'暂无其他队友'
  }catch(e){peersState.value='队友列表暂不可用'}
}
// 一键向某队友发起视频通话：房间号按双方账号确定（同一对永远同一间，方便重拨），并通知对方
function callPeer(target){if(!target)return;const me=myName.value||'指挥员';const pair=[me,target].sort().join('-').replace(/[^A-Za-z0-9_-]/g,'-');const roomId='call-'+pair;const q='roomId='+encodeURIComponent(roomId)+'&callType=WEB_APP&clientType=app&participantName='+encodeURIComponent(me)+'&maxParticipants=6&invitedUsers='+encodeURIComponent(target)+'&requireApproval=1&startWithMic=1&startWithCamera=0&invite='+encodeURIComponent(target);uni.navigateTo({url:'/pages/live-room/live-room?'+q})}
onMounted(()=>{const aiDraft=readCache('guidance-draft');if(aiDraft){draft.value={deviceId:aiDraft.deviceId||'',content:aiDraft.content||''};draftNotice.value='AI 已生成草稿，请人工核对后再发送';writeCache('guidance-draft',null)}refresh();loadPeers();timer=setInterval(refresh,6000)})
onUnmounted(()=>clearInterval(timer))
</script>
<template>
  <view class="screen secondary-screen">
    <view class="screen-head"><view><text class="screen-title">协同通讯</text><text class="screen-subtitle">文字指导可由头盔播报，并支持网页/手机音视频会议</text></view><view class="radio-state"><image src="/static/icons/radio.svg"/><text>链路在线</text></view></view>

    <button class="group-call-button" hover-class="group-call-button--pressed" @click="startCall">
      <view class="gci-ring"><image src="/static/icons/radio.svg" class="gci-icon"/></view>
      <view class="gci-text">
        <strong>发起群音视频会议</strong>
        <text>网页、手机、现场设备同时入会</text>
      </view>
      <text class="gci-arrow">›</text>
    </button>

    <view class="surface call-peers">
      <view class="section-heading"><text>视频通话 · 队友</text><text>{{ peers.length }} 位</text></view>
      <view v-if="!peers.length" class="empty-panel"><image src="/static/icons/message.svg"/><strong>{{ peersState || '暂无其他队友' }}</strong><text>注册账号后这里会列出可视频通话的同伴，点一下即可直接呼叫。</text></view>
      <scroll-view v-else scroll-y class="peer-scroll" :show-scrollbar="true" :enhanced="true">
        <view v-for="p in peers" :key="p.username" class="peer-row">
          <view class="peer-avatar">{{ p.username.slice(0,1).toUpperCase() }}</view>
          <view class="peer-meta"><text class="peer-name">{{ p.username }}<text v-if="p.online" class="peer-online-dot">在线</text></text><text class="peer-sub">点击向 TA 发起视频通话</text></view>
          <button class="peer-call" @click="callPeer(p.username)">视频通话</button>
        </view>
      </scroll-view>
    </view>

    <view class="surface compose">
      <view class="compose-head"><view><strong>发送现场指导</strong><text>内容应简短、明确、可执行</text></view><image src="/static/icons/send.svg"/></view>
      <text class="field-label">目标设备</text><picker :range="deviceOptions" @change="event=>draft.deviceId=deviceOptions[event.detail.value]"><view class="field picker"><view><image src="/static/icons/device.svg"/><text>{{ draft.deviceId||'请选择设备' }}</text></view><text>⌄</text></view></picker>
      <text class="field-label">快捷指令</text><scroll-view scroll-x class="template-scroll" :show-scrollbar="false"><view class="templates"><text v-for="item in templates" :key="item" @click="draft.content=item">{{ item }}</text></view></scroll-view>
      <text class="field-label">指导内容</text><view class="textarea-wrap"><textarea v-model="draft.content" maxlength="200" placeholder="输入明确、可执行的现场指导…"/><text>{{ draft.content.length }}/200</text></view>
      <view v-if="draftNotice" class="ai-draft-notice"><image src="/static/icons/spark.svg"/><text>{{ draftNotice }}</text></view>
      <button class="primary-button send-button" :loading="sending" :disabled="sending" @click="send"><image src="/static/icons/send.svg"/>发送指导</button>
    </view>
    <view class="section-heading"><text>通讯记录</text><text>{{ messages.length }} 条</text></view>
    <view v-for="message in feed" :key="message.id" class="surface message-card"><view class="message-head"><view><text class="device-avatar"><image src="/static/icons/device.svg"/></text><view><strong>{{ message.deviceId }}</strong><text>{{ time(message.createdAt) }}</text></view></view><text :class="['delivery-status',{failed:message.deliveryStatus==='FAILED'}]">{{ delivery(message.deliveryStatus) }}</text></view><text class="message-content">{{ message.content }}</text><view class="message-footer"><view><text :class="['message-dot',message.deliveryStatus!=='FAILED'?'done':'']"></text><text>指挥中心</text></view><text>→</text><view><text :class="['message-dot','target',{done:['PUBLISHED','PLAYED'].includes(message.deliveryStatus)}]"></text><text>现场设备</text></view></view></view>
    <view v-if="!feed.length" class="surface empty-panel"><image src="/static/icons/message.svg"/><strong>还没有现场指导</strong><text>选择设备并发送第一条明确指令，送达和播报状态会显示在这里。</text></view>
  </view>
</template>
<style>
.secondary-screen{padding-top:28rpx}.radio-state{display:flex;align-items:center;gap:8rpx;padding:11rpx 14rpx;border-radius:99rpx;color:#116c4b;background:#eaf8f2;font-size:19rpx}.radio-state image{width:29rpx;height:29rpx}.compose{padding:24rpx}.compose-head{display:flex;align-items:flex-start;justify-content:space-between}.compose-head>view{display:flex;flex-direction:column;gap:6rpx}.compose-head strong{font-size:28rpx}.compose-head text{color:#667085;font-size:19rpx}.compose-head>image{width:46rpx;height:46rpx}.field-label{display:block;margin:20rpx 0 9rpx;color:#344054;font-size:21rpx;font-weight:620}.field{width:100%;min-height:80rpx;border:1rpx solid #dbe2ea;border-radius:16rpx;color:#172033;background:#f7f9fb;font-size:23rpx}.picker,.picker>view{display:flex;align-items:center}.picker{justify-content:space-between;padding:0 18rpx}.picker>view{gap:9rpx}.picker image{width:30rpx;height:30rpx}.picker>text{color:#8a94a6}.template-scroll{width:100%;white-space:nowrap}.templates{display:inline-flex;gap:10rpx;padding-right:18rpx}.templates text{max-width:380rpx;padding:13rpx 18rpx;border:1rpx solid #cdd9f8;border-radius:99rpx;color:#2457e6;background:#f3f6ff;font-size:20rpx}.textarea-wrap{position:relative;overflow:hidden;border:1rpx solid #dbe2ea;border-radius:18rpx;background:#f7f9fb}.textarea-wrap textarea{width:100%;height:190rpx;padding:18rpx;color:#172033;font-size:23rpx;line-height:1.55}.textarea-wrap>text{position:absolute;right:15rpx;bottom:11rpx;color:#98a2b3;font-size:17rpx}.send-button{display:flex;width:100%;align-items:center;justify-content:center;gap:9rpx;margin-top:20rpx}.send-button image{width:31rpx;height:31rpx;filter:brightness(0) invert(1)}.message-card{margin-bottom:15rpx;padding:23rpx}.message-head,.message-head>view{display:flex;align-items:center}.message-head{justify-content:space-between;gap:18rpx}.message-head>view{gap:12rpx}.device-avatar{display:flex;width:48rpx;height:48rpx;align-items:center;justify-content:center;border-radius:16rpx;background:#e8f0f9}.device-avatar image{width:30rpx;height:30rpx}.message-head strong{font-size:25rpx;color:#172033}.message-head>view>text{display:block;color:#667085;font-size:18rpx}.delivery-status{padding:5rpx 12rpx;border-radius:99rpx;background:#ecf6f1;color:#177252;font-size:18rpx;font-weight:650}.delivery-status.failed{color:#b42330;background:#fff1f3}.message-content{margin:12rpx 0;color:#344054;font-size:23rpx;line-height:1.55;word-break:break-all}.message-footer{display:flex;align-items:center;gap:10rpx;margin-top:12rpx;color:#667085;font-size:18rpx}.message-footer .message-dot{display:inline-block;width:10rpx;height:10rpx;border-radius:50%;background:#d0d5dd}.message-footer .message-dot.done{background:#178c61}.message-footer .message-dot.target.done{background:#2457e6}.message-footer>view{display:flex;align-items:center;gap:6rpx}
.ai-draft-notice{display:flex;align-items:center;gap:8rpx;margin-top:12rpx;padding:11rpx 13rpx;border-radius:13rpx;color:#2457e6;background:#eef3ff;font-size:18rpx}.ai-draft-notice image{width:27rpx;height:27rpx}
.group-call-button{position:relative;display:flex;min-height:116rpx;align-items:center;gap:18rpx;margin:0 22rpx 24rpx;padding:0 22rpx;border:1rpx solid rgba(34,211,238,.42);border-radius:24rpx;background:linear-gradient(105deg,rgba(15,23,42,.95),rgba(8,20,38,.98));box-shadow:0 16rpx 44rpx rgba(0,0,0,.35),0 0 48rpx rgba(34,211,238,.14);text-align:left;color:#fff;overflow:hidden}
.group-call-button::after{border:0}
.gci-ring{width:64rpx;height:64rpx;flex:0 0 64rpx;display:flex;align-items:center;justify-content:center;border-radius:50%;background:rgba(34,211,238,.14);border:1rpx solid rgba(125,211,252,.45);box-shadow:0 0 26rpx rgba(34,211,238,.4)}
.gci-icon{width:34rpx;height:34rpx;filter:brightness(0) invert(1)}
.gci-text{flex:1;min-width:0;display:flex;flex-direction:column;gap:6rpx}
.group-call-button strong{font-size:29rpx;font-weight:800;color:#fff;text-shadow:0 0 18rpx rgba(125,211,252,.4)}
.gci-text text{font-size:20rpx;color:#94a3b8}
.gci-arrow{color:#22d3ee;font-size:42rpx;line-height:1;text-shadow:0 0 14rpx rgba(34,211,238,.5)}
.group-call-button--pressed{opacity:.85;transform:scale(.99)}
.call-peers{margin-bottom:18rpx;padding:22rpx}.call-peers .section-heading{margin:0 0 14rpx}
.peer-scroll{max-height:480rpx}
.peer-row{display:flex;align-items:center;gap:16rpx;padding:15rpx 4rpx;border-bottom:1rpx solid #eef2f6}
.peer-row:last-child{border-bottom:0}
.peer-avatar{display:flex;width:64rpx;height:64rpx;flex:0 0 64rpx;align-items:center;justify-content:center;border-radius:18rpx;background:#eaf1ff;color:#2457e6;font-size:27rpx;font-weight:760}
.peer-meta{flex:1;min-width:0;display:flex;flex-direction:column;gap:4rpx}
.peer-name{color:#172033;font-size:27rpx;font-weight:680}
.peer-online-dot{display:inline-flex;align-items:center;gap:6rpx;margin-left:10rpx;padding:2rpx 10rpx;border-radius:99rpx;background:#dcfce7;color:#166534;font-size:18rpx;font-weight:620}
.peer-online-dot::before{content:'';width:10rpx;height:10rpx;border-radius:50%;background:#22c55e}
.peer-sub{color:#8a94a6;font-size:19rpx}
.peer-call{display:flex;align-items:center;justify-content:center;flex:0 0 auto;min-height:62rpx;padding:0 26rpx;border:0;border-radius:14rpx;background:linear-gradient(105deg,#0ea5e9,#22d3ee);color:#020617;font-size:23rpx;font-weight:700;line-height:1;box-shadow:0 8rpx 22rpx rgba(14,165,233,.25)}
.peer-call:active{filter:brightness(.95)}
</style>
