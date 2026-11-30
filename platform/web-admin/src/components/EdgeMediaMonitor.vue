<script setup>
import { computed, onBeforeUnmount, onMounted, ref } from 'vue'
import { getSessionToken } from '../composables/useAuth.js'

const props = defineProps({ deviceId: { type: String, required: true }, cameraId: { type: String, default: '' }, demoMode: Boolean })
const apiBase = import.meta.env.VITE_API_BASE || `${window.location.origin}/api`
const storedKey = `rescue-edge-camera-url:${props.deviceId}`
const streamUrl = ref(window.localStorage.getItem(storedKey) || '')
const activeStreamUrl = ref('')
const streamState = ref('尚未连接画面')
const mediaState = ref(props.demoMode ? '演示模式不连接真实设备媒体' : '尚未开始收听或传话')
const helmetOnlineAt = ref(null), now = ref(Date.now())
const listening = ref(false), talking = ref(false), starting = ref(false), canTransmit = ref(false)
const audioFresh = computed(() => helmetOnlineAt.value && now.value - helmetOnlineAt.value.getTime() < 5000)
let disposed = false, generation = 0, pullTimer, statusTimer, clockTimer
let audioContext, nextPlaybackAt = 0, lastSequence = 0
let microphoneStream, processor, inputSource, silentGain
let transmitBuffer = [], posting = false, downlinkSession = ''
const players = new Set(), requests = new Set()

function authHeaders(extra = {}) {
  const token = getSessionToken()
  return token ? { Authorization: `Bearer ${token}`, ...extra } : extra
}
async function mediaFetch(path, options = {}) {
  if (props.demoMode) throw new Error('演示模式不连接真实设备媒体')
  const controller = new AbortController()
  requests.add(controller)
  const timeout = setTimeout(() => controller.abort(), 5000)
  try {
    const response = await fetch(`${apiBase}${path}`, { ...options, headers: authHeaders(options.headers), signal: controller.signal, cache: 'no-store' })
    if (!response.ok && response.status !== 204) {
      let message = ''
      try { message = (await response.json()).message || '' } catch {}
      throw new Error(message || ({401:'登录已失效，请重新登录',403:'当前账号没有传话权限',409:'传话会话已停止，请重新开始'}[response.status]) || `媒体请求失败 (${response.status})`)
    }
    return response
  } finally { clearTimeout(timeout); requests.delete(controller) }
}
function mediaPath(suffix) { return `/edge-media/devices/${encodeURIComponent(props.deviceId)}/${suffix}` }
function connectStream() {
  if (props.demoMode) { streamState.value = '演示模式不连接真实摄像头'; return }
  try {
    const url = new URL(streamUrl.value.trim())
    if (!['http:', 'https:'].includes(url.protocol) || url.username || url.password) throw new Error('请输入不含账号密码的 HTTP(S) 摄像头地址')
    if (window.location.protocol === 'https:' && url.protocol === 'http:') throw new Error('HTTPS 页面不能直接接入 HTTP 摄像头，请使用 HTTPS 网关或本地 HTTP 测试页')
    if (!url.pathname.endsWith('/stream')) url.pathname = url.pathname.replace(/\/$/, '') + '/stream'
    activeStreamUrl.value = url.toString(); window.localStorage.setItem(storedKey, activeStreamUrl.value)
    streamState.value = '正在连接画面；须人工核对连续更新'
  } catch (error) { streamState.value = error.message || '地址无效，请检查摄像头网络' }
}
function stopStream() { activeStreamUrl.value = ''; streamState.value = '画面已停止' }
function onStreamReady() { streamState.value = '图像已加载；连续直播更新仍须人工核对' }
function onStreamError() { stopStream(); streamState.value = '画面不可达，请核对摄像头地址、网络及 HTTPS 限制' }
async function ensureOutputContext() {
  if (!audioContext || audioContext.state === 'closed') audioContext = new AudioContext()
  if (audioContext.state === 'suspended') await audioContext.resume()
  nextPlaybackAt = audioContext.currentTime + 0.06
}
function stopPlayback() {
  for (const source of players) { try { source.stop() } catch {} source.disconnect() }
  players.clear(); nextPlaybackAt = 0
}
function schedulePcm(buffer) {
  if (!listening.value || !audioContext || disposed) return
  if (!buffer.byteLength || buffer.byteLength % 2) { mediaState.value = '收到无效音频帧'; return }
  const input = new Int16Array(buffer)
  const output = audioContext.createBuffer(1, input.length, 16000)
  const channel = output.getChannelData(0)
  for (let index = 0; index < input.length; index++) channel[index] = input[index]/32768
  if (nextPlaybackAt > audioContext.currentTime + .3) stopPlayback()
  const source = audioContext.createBufferSource(); source.buffer = output; source.connect(audioContext.destination)
  players.add(source); source.onended = () => { players.delete(source); source.disconnect() }
  nextPlaybackAt = Math.max(nextPlaybackAt, audioContext.currentTime + .05)
  source.start(nextPlaybackAt); nextPlaybackAt += output.duration
}
async function pullAudio() {
  if (disposed || !listening.value) return
  const epoch = generation
  try {
    const response = await mediaFetch(mediaPath(`uplink?after=${lastSequence}`))
    if (disposed || epoch !== generation || !listening.value) return
    if (response.status === 204) mediaState.value = '尚无现场音频 / 已断流，等待设备上传'
    else {
      lastSequence = Number(response.headers.get('X-Edge-Sequence') || lastSequence)
      const captured = response.headers.get('X-Edge-Captured-At')
      helmetOnlineAt.value = captured ? new Date(captured) : null
      const pcm = await response.arrayBuffer()
      if (disposed || epoch !== generation || !listening.value) return
      schedulePcm(pcm)
      if (epoch === generation) mediaState.value = '收到现场音频帧；不代表传话已播放'
    }
  } catch (error) { if (!disposed && epoch === generation) mediaState.value = error.message || '音频请求失败，请停止后重试' }
  finally { if (!disposed && epoch === generation && listening.value) pullTimer = setTimeout(pullAudio, 60) }
}
async function enableListening() {
  if (props.demoMode || listening.value) return
  const epoch = generation
  try {
    await ensureOutputContext()
    if (disposed || epoch !== generation) return
    listening.value = true; mediaState.value = '播放已启用，等待现场声音'; pullAudio()
  } catch (error) { mediaState.value = error.message || '浏览器不允许播放，请检查权限后重试' }
}
function resampleToPcm16(input, sourceRate) {
  const ratio = sourceRate/16000, output = new Int16Array(Math.floor(input.length/ratio))
  for (let out = 0; out < output.length; out++) {
    const start = Math.floor(out*ratio), end = Math.min(input.length, Math.max(start+1, Math.floor((out+1)*ratio)))
    let sum = 0; for (let index = start; index < end; index++) sum += input[index]
    output[out] = Math.max(-32768, Math.min(32767, Math.round(sum/Math.max(1,end-start)*32767)))
  }
  return output
}
async function flushTalkBuffer() {
  if (posting || !talking.value || transmitBuffer.length < 1024) return
  const epoch = generation, session = downlinkSession
  posting = true
  try {
    const samples = new Int16Array(transmitBuffer.splice(0,1024))
    await mediaFetch(mediaPath('downlink'), { method:'POST', headers:{'Content-Type':'application/octet-stream','X-Edge-Session':session}, body:samples.buffer })
    if (epoch === generation) mediaState.value = '语音帧已交给后台；设备实际播放须现场确认'
  } catch (error) {
    if (!disposed && epoch === generation) { disconnectDeviceAudio(); mediaState.value = error.message || '传话失败，已停止采集，请重试' }
  } finally {
    if (epoch === generation) posting = false
    if (!disposed && epoch === generation && talking.value && transmitBuffer.length >= 1024) flushTalkBuffer()
  }
}
async function startTalking() {
  if (props.demoMode || !canTransmit.value || talking.value || starting.value) return
  if (!navigator.mediaDevices?.getUserMedia) { mediaState.value = '麦克风不可用，请在 HTTPS 或 localhost 下打开并检查权限'; return }
  const epoch = generation
  starting.value = true
  try {
    const stream = await navigator.mediaDevices.getUserMedia({ audio:{channelCount:1,echoCancellation:true,noiseSuppression:true} })
    if (disposed || epoch !== generation) { stream.getTracks().forEach(t => t.stop()); return }
    microphoneStream = stream
    await ensureOutputContext()
    if (disposed || epoch !== generation) { stream.getTracks().forEach(t => t.stop()); return }
    const response = await mediaFetch(mediaPath('downlink/session'), { method:'POST' })
    const session = (await response.json()).sessionId
    if (disposed || epoch !== generation) {
      closeSession(session); stream.getTracks().forEach(t => t.stop()); return
    }
    downlinkSession = session
    inputSource = audioContext.createMediaStreamSource(stream)
    processor = audioContext.createScriptProcessor(2048,1,1)
    processor.onaudioprocess = event => {
      if (!talking.value || epoch !== generation) return
      transmitBuffer.push(...resampleToPcm16(event.inputBuffer.getChannelData(0),audioContext.sampleRate))
      if (transmitBuffer.length > 4096) { transmitBuffer = transmitBuffer.slice(-2048); mediaState.value = '网络较慢，已丢弃过期语音帧' }
      flushTalkBuffer()
    }
    inputSource.connect(processor); silentGain = audioContext.createGain(); silentGain.gain.value = 0
    processor.connect(silentGain); silentGain.connect(audioContext.destination)
    talking.value = true; mediaState.value = '麦克风已启用；设备播放未经回执确认'
  } catch (error) {
    if (epoch === generation && !disposed) { disconnectDeviceAudio(); mediaState.value = error.name === 'NotAllowedError' ? '麦克风权限被拒绝，请授权后重试；仍可单独收听' : error.message || '传话启动失败，请检查网络' }
  } finally { if (epoch === generation) starting.value = false }
}
function closeSession(session) {
  if (!session || props.demoMode) return
  // Invalidate this stream server-side; late POSTs carrying its old ID are rejected.
  fetch(`${apiBase}${mediaPath('downlink/session')}`, { method:'DELETE', headers:authHeaders({'X-Edge-Session':session}),keepalive:true }).catch(() => {})
}
function disconnectDeviceAudio() {
  generation++; clearTimeout(pullTimer)
  for (const controller of requests) controller.abort()
  requests.clear(); listening.value = false; talking.value = false; starting.value = false
  if (processor) { processor.onaudioprocess = null; processor.disconnect() }; processor = null
  inputSource?.disconnect(); inputSource = null; silentGain?.disconnect(); silentGain = null
  microphoneStream?.getTracks().forEach(t => t.stop()); microphoneStream = null
  transmitBuffer = []; posting = false; stopPlayback()
  closeSession(downlinkSession); downlinkSession = ''
  audioContext?.close().catch(() => {}); audioContext = null
  mediaState.value = '音频已停止；积压语音会被清除或在 3 秒内过期'
}
async function refreshStatus() {
  if (disposed || props.demoMode) return
  try {
    const response = await mediaFetch(mediaPath('status')), status = await response.json()
    if (!disposed) helmetOnlineAt.value = status.lastUplinkAt ? new Date(status.lastUplinkAt) : null
  } catch (error) { if (!disposed && !listening.value && !talking.value) mediaState.value = error.message || '媒体后台不可达' }
}
onMounted(async () => {
  clockTimer = setInterval(() => { now.value = Date.now() },1000)
  if (props.demoMode) return
  refreshStatus(); statusTimer = setInterval(refreshStatus,3000)
  try { const response = await mediaFetch('/auth/me'); canTransmit.value = ['ADMIN','COMMANDER'].includes((await response.json()).role) } catch {}
})
onBeforeUnmount(() => {
  disposed = true; clearInterval(statusTimer); clearInterval(clockTimer)
  disconnectDeviceAudio(); stopStream()
})
</script>

<template>
  <article class="edge-media panel" aria-labelledby="edge-media-title">
    <header class="edge-media__head">
      <div>
        <span class="edge-media__eyebrow">WEBSITE ↔ DEVICE</span>
        <h3 id="edge-media-title">现场画面、收听与传话</h3>
        <p>音频目标：<b>{{ props.deviceId }}</b>；关联摄像头：<b>{{ props.cameraId || '未绑定，请先配置' }}</b>。现有硬件按可用半双工模式验收。</p>
      </div>
      <span class="edge-media__badge" :class="{ 'edge-media__badge--online': audioFresh }" role="status">
        {{ audioFresh ? '最近收到音频' : '音频未上报 / 断流' }}
      </span>
    </header>

    <div class="edge-media__grid">
      <section class="edge-media__stage" aria-label="头盔现场视频">
        <img v-if="activeStreamUrl" :src="activeStreamUrl" alt="头盔摄像头实时画面" @load="onStreamReady" @error="onStreamError">
        <div v-else class="edge-media__empty">手动连接关联摄像头；不会自动开启真实画面</div>
        <span class="edge-media__stream-state" role="status">{{ streamState }}</span>
      </section>

      <section class="edge-media__audio" aria-label="头盔双向设备语音">
        <div class="edge-media__audio-state">
          <span :class="['edge-media__dot', { 'edge-media__dot--active': listening || talking }]"></span>
          <p role="status">{{ mediaState }}</p>
        </div>
        <button v-if="!listening" :disabled="props.demoMode" class="edge-media__control edge-media__control--listen" type="button" @click="enableListening">收听现场声音</button>
        <button v-if="!talking" :disabled="props.demoMode || starting || !canTransmit" class="edge-media__control edge-media__control--talk" type="button" @click="startTalking">{{ starting ? '正在启动麦克风…' : '开始向设备传话' }}</button>
        <button v-if="listening || talking || starting" class="edge-media__control edge-media__control--stop" type="button" @click="disconnectDeviceAudio">停止全部音频</button>
        <small>收听不需要麦克风。传话仅限指挥员/管理员，且只在点击后采集；后台收帧不等于头盔已播放。</small>
      </section>
    </div>
    <details class="edge-media__advanced">
      <summary>局域网测试画面设置</summary>
      <form class="edge-media__address" @submit.prevent="connectStream">
        <label for="edge-camera-address">关联摄像头地址</label>
        <input id="edge-camera-address" v-model="streamUrl" inputmode="url" placeholder="http://192.168.x.x:81/stream" autocomplete="off">
        <button class="btn-primary" type="submit" :disabled="props.demoMode">连接画面</button>
        <button v-if="activeStreamUrl" type="button" @click="stopStream">停止画面</button>
      </form>
    </details>
  </article>
</template>

<style scoped>
.edge-media{flex-shrink:0;margin:18px 18px 0;padding:0;overflow:hidden}.edge-media__head{display:flex;align-items:flex-start;justify-content:space-between;gap:18px;padding:20px 22px 16px}.edge-media__eyebrow{display:block;color:#54739d;font-size:10px;font-weight:800;letter-spacing:.12em}.edge-media h3{margin:5px 0 4px;color:#1d2c49;font-size:19px}.edge-media p{margin:0;color:#526985;font-size:13px;line-height:1.6}.edge-media__badge{flex:0 0 auto;border-radius:999px;background:#f1f4f8;color:#63728b;padding:7px 10px;font-size:12px;font-weight:800}.edge-media__badge--online{background:#eaf8f3;color:#218164}.edge-media__address{display:grid;grid-template-columns:auto minmax(220px,1fr) auto;align-items:center;gap:10px;padding:12px 22px;border-top:1px solid #e8edf4;border-bottom:1px solid #e8edf4;background:#f9fbff}.edge-media__address label{color:#415a77;font-size:12px;font-weight:800}.edge-media__address input{min-width:0;border:1px solid #dbe4f0;border-radius:10px;padding:9px 11px;color:#243b5b;font:inherit;font-size:13px}.edge-media__address input:focus{outline:3px solid rgba(63,116,246,.14);border-color:#8eacf7}.edge-media__grid{display:grid;grid-template-columns:minmax(0,1.7fr) minmax(245px,.72fr)}.edge-media__stage{position:relative;display:grid;min-height:330px;place-items:center;background:linear-gradient(145deg,#16243a,#273956);overflow:hidden}.edge-media__stage img{display:block;width:100%;height:100%;min-height:330px;object-fit:contain;background:#101c2d}.edge-media__empty{max-width:260px;color:#b9c9dc;text-align:center;font-size:13px;line-height:1.7}.edge-media__stream-state{position:absolute;left:13px;bottom:12px;max-width:calc(100% - 26px);padding:6px 9px;border-radius:8px;background:rgba(11,23,41,.72);color:#edf5ff;font-size:11px;backdrop-filter:blur(6px)}.edge-media__audio{display:flex;flex-direction:column;gap:10px;padding:20px;border-left:1px solid #e8edf4;background:#fff}.edge-media__audio-state{display:flex;align-items:flex-start;gap:8px;min-height:47px}.edge-media__audio-state p{color:#39516f;font-weight:700}.edge-media__dot{width:9px;height:9px;flex:0 0 9px;margin-top:6px;border-radius:50%;background:#a8b5c5}.edge-media__dot--active{background:#2db385;box-shadow:0 0 0 4px #dff5ec}.edge-media__control{min-height:44px;border:1px solid #dbe5f2;border-radius:10px;background:#fff;color:#324b70;font:700 13px "MiSans","Microsoft YaHei",sans-serif;cursor:pointer;transition:.18s ease}.edge-media__control:hover{border-color:#9ab5f7;background:#f4f7ff}.edge-media__control:focus-visible{outline:3px solid rgba(63,116,246,.28);outline-offset:2px}.edge-media__control--listen{border-color:#b8d5ff;background:#edf4ff;color:#2e68d7}.edge-media__control--talk{border-color:#3f74f6;background:#3f74f6;color:#fff;box-shadow:0 7px 16px rgba(63,116,246,.16)}.edge-media__control--stop{border-color:#f0cdd2;background:#fff4f5;color:#b54a5c}.edge-media__audio small{margin-top:auto;color:#6b7e96;font-size:11px;line-height:1.55}@media(max-width:820px){.edge-media{margin:14px 14px 0}.edge-media__head{padding:16px;display:block}.edge-media__badge{display:inline-block;margin-top:10px}.edge-media__address{grid-template-columns:1fr;padding:12px 16px}.edge-media__grid{grid-template-columns:1fr}.edge-media__stage,.edge-media__stage img{min-height:240px}.edge-media__audio{border-left:0;border-top:1px solid #e8edf4;padding:16px}}
.edge-media__advanced{border-top:1px solid #e8edf4;background:#fbfcff}.edge-media__advanced summary{padding:10px 20px;color:#55718f;font-size:11px;font-weight:800;cursor:pointer}.edge-media__advanced .edge-media__address{border:0;background:transparent;padding:4px 20px 14px}@media(max-width:820px){.edge-media__advanced summary{padding:10px 16px}.edge-media__advanced .edge-media__address{padding:4px 16px 14px}}
.edge-media__control:disabled{opacity:.5;cursor:not-allowed}.edge-media__address{grid-template-columns:auto minmax(0,1fr) auto auto}@media(max-width:820px){.edge-media__address{grid-template-columns:1fr}}</style>
