import assert from 'node:assert/strict'
import { readFileSync } from 'node:fs'

// Execute the component's real lifecycle logic with mocked browser APIs.
// No microphone, camera, backend, or ESP32 is contacted by this test.
const source = readFileSync(new URL('../src/components/EdgeMediaMonitor.vue', import.meta.url), 'utf8')
const code = source.split('<script setup>')[1].split('</script>')[0]
  .replace(/^import .*$/gm, '').replace("import.meta.env.VITE_API_BASE", "''")
const AsyncFunction = Object.getPrototypeOf(async function(){}).constructor
async function harness({demo=false, mic, responder} = {}) {
  let mounted, unmounted, micCalls=0, closes=0, stopped=0
  const calls=[]
  const stream={getTracks:()=>[{stop(){stopped++}}]}
  class Context {
    state='running'; currentTime=0; sampleRate=48000; destination={}
    async close(){this.state='closed';closes++}
    createMediaStreamSource(){return {connect(){},disconnect(){}}}
    createScriptProcessor(){return {connect(){},disconnect(){},onaudioprocess:null}}
    createGain(){return {connect(){},disconnect(){},gain:{value:1}}}
    createBuffer(channels,length,rate){return {getChannelData:()=>new Float32Array(length),duration:length/rate}}
    createBufferSource(){return {connect(){},disconnect(){},start(){},stop(){stopped++}}}
  }
  const defaultResponse={ok:true,status:204,headers:new Headers(),json:async()=>({sessionId:'unit-session'}),arrayBuffer:async()=>new ArrayBuffer(0)}
  const instance = await new AsyncFunction('ref','computed','defineProps','getSessionToken','window','navigator','AudioContext','fetch','onMounted','onBeforeUnmount','setTimeout','clearTimeout','setInterval','clearInterval',
    code + '\nreturn {enableListening,startTalking,disconnectDeviceAudio,connectStream,mediaState,streamState,listening,talking,starting,canTransmit,schedulePcm};')(
    value=>({value}),fn=>({get value(){return fn()}}),()=>({deviceId:'helmet_test',cameraId:'camera_test',demoMode:demo}),()=> 'unit-token',
    {location:{origin:'http://localhost',protocol:'http:'},localStorage:{getItem:()=>'',setItem(){}}},
    {mediaDevices:{getUserMedia:async()=>{micCalls++;return mic ? mic(stream) : stream}}},Context,
    async(url,options={})=>{calls.push({url,options});return responder ? responder(url,options,defaultResponse) : defaultResponse},
    fn=>{mounted=fn},fn=>{unmounted=fn},()=>1,()=>{},()=>1,()=>{})
  return {...instance,calls,stream,mount:()=>mounted(),unmount:()=>unmounted(),counts:()=>({micCalls,closes,stopped})}
}
const tick=()=>new Promise(resolve=>setImmediate(resolve))
const demo=await harness({demo:true}); await demo.mount(); demo.canTransmit.value=true
await demo.enableListening(); await demo.startTalking(); demo.connectStream(); demo.unmount()
assert.equal(demo.calls.length,0); assert.equal(demo.counts().micCalls,0)
assert.match(demo.streamState.value,/已停止/)

const listen=await harness(); await listen.enableListening(); await tick()
assert.equal(listen.counts().micCalls,0,'listening must not request a microphone')
listen.schedulePcm(new Int16Array([10,20]).buffer); listen.disconnectDeviceAudio()
assert.equal(listen.listening.value,false); assert.equal(listen.counts().closes,1); assert.equal(listen.counts().stopped,1)

const denied=await harness({mic:async()=>{throw Object.assign(new Error('denied'),{name:'NotAllowedError'})}})
denied.canTransmit.value=true; await denied.startTalking()
assert.match(denied.mediaState.value,/权限被拒绝/); assert.equal(denied.talking.value,false); assert.equal(denied.starting.value,false)

let finishPermission
const late=await harness({mic:stream=>new Promise(resolve=>{finishPermission=()=>resolve(stream)})})
late.canTransmit.value=true; const permission=late.startTalking(); await tick(); late.unmount(); finishPermission(); await permission
assert.equal(late.counts().stopped,1); assert.equal(late.calls.length,0,'late microphone grant cannot restart a stopped component')

let finishSession
const waiting=await harness({responder:(url,options,response)=> options.method==='POST'
  ? new Promise(resolve=>{finishSession=()=>resolve(response)}) : Promise.resolve(response)})
waiting.canTransmit.value=true; const session=waiting.startTalking(); await tick(); waiting.disconnectDeviceAudio(); finishSession(); await session
assert.equal(waiting.talking.value,false); assert.ok(waiting.counts().stopped>=1)
assert.ok(waiting.calls.some(c=>c.options.method==='DELETE' && c.options.headers['X-Edge-Session']==='unit-session'))
assert.equal(waiting.calls.filter(c=>c.url.endsWith('/downlink')).length,0)
console.log('media lifecycle checks passed: demo isolation, mic-free listening, playback stop, denied/late permission, late session cleanup (mock APIs, not hardware acceptance)')
