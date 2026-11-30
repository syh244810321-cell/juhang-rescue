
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
function startCall(){uni.navigateTo({url:'/pages/live-setup/live-setup?roomId=command-center'})}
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
function callPeer(target){if(!target)return;const me=myName.value||'指挥员';const pair=[me,target].sort().join('-').replace(/[^A-Za-z0-9_-]/g,'-');const roomId='call-'+pair;const q='roomId='+encodeURIComponent(roomId)+'&callType=WEB_APP&clientType=app&participantName='+encodeURIComponent(me)+'&maxParticipants=6&invitedUsers='+encodeURIComponent(target)+'&requireApproval=1&startWithMic=1&startWithCamera=1&invite='+encodeURIComponent(target);uni.navigateTo({url:'/pages/live-room/live-room?'+q})}
onMounted(()=>{const aiDraft=readCache('guidance-draft');if(aiDraft){draft.value={deviceId:aiDraft.deviceId||'',content:aiDraft.content||''};draftNotice.value='AI 已生成草稿，请人工核对后再发送';writeCache('guidance-draft',null)}refresh();loadPeers();timer=setInterval(refresh,6000)})
onUnmounted(()=>clearInterval(timer))
