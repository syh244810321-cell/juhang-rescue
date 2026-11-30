import assert from 'node:assert/strict'
import { readFileSync, readdirSync } from 'node:fs'
import { createRequire } from 'node:module'
import { fileURLToPath } from 'node:url'

const require = createRequire(import.meta.url)
const { parse, compileScript, compileTemplate } = createRequire(require.resolve('vue'))('@vue/compiler-sfc')
const read = path => readFileSync(new URL(path, import.meta.url), 'utf8')
const moduleFromText = text => import(`data:text/javascript;base64,${Buffer.from(text).toString('base64')}`)
const rules = await moduleFromText(read('../../mobile-app/utils/device-state.js'))
const now = Date.parse('2026-10-02T12:00:00+08:00')
const presence = [{ deviceId: 'helmet_01', status: 'ONLINE', lastSeenAt: '2026-10-02T12:00:00+08:00' }]
const latest = [{ deviceId: 'helmet_01', timestamp: '2026-10-02T11:55:00+08:00', latitude: 28, longitude: 120 }]
for (const status of ['RESOLVED', 'FALSE_ALARM', 'CANCELLED']) {
  assert.equal(rules.isTerminal(status), true)
  assert.equal(rules.buildDeviceRows(latest, presence, [{ deviceId: 'helmet_01', type: 'SOS', status }], now)[0].sos, false)
}
const old = rules.buildDeviceRows(latest, presence, [], now)[0]
assert.equal(old.online, true)
assert.equal(old.stale, true, 'fresh heartbeat must not make old telemetry fresh')
assert.equal(old.ageSeconds, 300)
const missing = rules.buildDeviceRows([], presence, [], now)[0]
assert.equal(missing.dataFreshness, 'NO_TELEMETRY')
assert.equal(missing.ageSeconds, null)
assert.equal(rules.buildDeviceRows([{ deviceId: 'helmet_01', timestamp: 'invalid' }], presence, [], now)[0].stale, true)
assert.equal(rules.buildDeviceRows([{ deviceId: 'helmet_01', timestamp: '2026-10-02T11:59:00+08:00' }], presence, [], now)[0].stale, false)
assert.equal(rules.hasValidPosition({ latitude: 0, longitude: 0 }), false)
assert.equal(rules.hasValidPosition({ latitude: 99, longitude: 120 }), false)
assert.equal(rules.hasValidPosition({ latitude: 28, longitude: 120 }), true)
assert.equal(rules.canDispatchEvent({ status: 'OPEN' }), false)
assert.equal(rules.canDispatchEvent({ status: 'ACKNOWLEDGED' }), true)

// Run the real mobile request wrapper against controlled HTTP responses.
globalThis.__cleared = 0
let response = { statusCode: 409, data: { code: 'INVALID_EVENT_TRANSITION', message: '状态已变化，请刷新' } }
let sentHeader
globalThis.uni = {
  request(options) { sentHeader = options.header; options.success(response) },
  showToast() {}, reLaunch() {}
}
const wrapper = read('../../mobile-app/utils/request.js').replace(/^import .*$/gm, '')
const { request } = await moduleFromText(`const API_BASE='https://example.invalid/api'; const getSessionToken=()=> 'test'; const clearSessionToken=()=>globalThis.__cleared++;\n${wrapper}`)
await assert.rejects(request('/events'), error => error.status === 409 && error.message === response.data.message)
assert.equal(sentHeader.Authorization, 'Bearer test')
response = { statusCode: 401, data: {} }
await assert.rejects(request('/events'), error => error.status === 401)
assert.equal(globalThis.__cleared, 1)
response = { statusCode: 204 }
assert.equal(await request('/events'), null)
// Exercise actual App access helper with controlled profiles/bindings.
let currentToken='field-token', currentProfile={username:'field-one',role:'FIELD'}
const accessCode=read('../../mobile-app/utils/access.js').replace(/^import .*$/gm,'')
const AccessFactory=Object.getPrototypeOf(async function(){}).constructor
const accessModule=await new AccessFactory('ref','computed','request','getSessionToken',accessCode.replace('export function useAccess','function useAccess')+'\nreturn useAccess();')(
  value=>({value}),fn=>({get value(){return fn()}}),
  async path=>path==='/auth/me'?currentProfile:[{wearerAccount:'field-one',helmetId:'helmet_own',wristbandId:'vest_own'},{wearerAccount:'other',helmetId:'helmet_other'}],()=>currentToken)
await accessModule.refreshAccess()
assert.equal(accessModule.canCommand.value,false)
assert.equal(accessModule.canFeedback({assignedDeviceId:'helmet_own',deliveryStatus:'ACKED',status:'PENDING'}),true)
assert.equal(accessModule.canFeedback({assignedDeviceId:'helmet_other',deliveryStatus:'ACKED',status:'PENDING'}),false)
assert.equal(accessModule.canFeedback({assignedDeviceId:'helmet_own',deliveryStatus:'SENT',status:'PENDING'}),false)
currentToken='command-token';currentProfile={username:'command-one',role:'COMMANDER'};await accessModule.refreshAccess()
assert.equal(accessModule.canCommand.value,true)
assert.equal(accessModule.canFeedback({assignedDeviceId:'helmet_other',deliveryStatus:'ACKED',status:'DONE'}),false)
delete globalThis.uni
delete globalThis.__cleared

// Unsupported demo operations must fail before session access or network calls.
const webSource = read('../src/composables/useRescue.js')
const requestStart = webSource.indexOf('async function request(')
const requestEnd = webSource.indexOf('\nfunction normalizeModuleCatalog', requestStart)
assert.ok(requestStart >= 0 && requestEnd > requestStart)
const demoRequest = await moduleFromText(`const demoMode=true;\nexport ${webSource.slice(requestStart, requestEnd)}`)
await assert.rejects(demoRequest.request('/devices/helmet_01/navigate', { method: 'POST' }), /演示模式不可执行/)
await assert.rejects(demoRequest.request('/devices/helmet_01/navigation'), /演示模式不可执行/)

const components = [
  '../src/components/MeetingWorkspace.vue', '../src/components/TaskView.vue',
  '../src/components/EdgeMediaMonitor.vue',
  '../../mobile-app/pages/index/index.vue', '../../mobile-app/pages/devices/devices.vue',
  '../../mobile-app/pages/events/events.vue', '../../mobile-app/pages/dispatch/dispatch.vue'
]
function collectVue(folder){return readdirSync(new URL(folder,import.meta.url),{withFileTypes:true}).flatMap(entry=>entry.isDirectory()?collectVue(`${folder}/${entry.name}`):entry.name.endsWith('.vue')?[`${folder}/${entry.name}`]:[])}
for(const path of collectVue('../../mobile-app/pages')) if(!components.includes(path)) components.push(path)
for(const path of collectVue('../src')) if(!components.includes(path)) components.push(path)
JSON.parse(read('../../mobile-app/pages.json')); JSON.parse(read('../../mobile-app/manifest.json'))
for (const path of components) {
  const source = read(path)
  const filename = fileURLToPath(new URL(path, import.meta.url))
  const { descriptor, errors } = parse(source, { filename })
  assert.deepEqual(errors, [], `SFC parse: ${path}`)
  if (descriptor.scriptSetup) compileScript(descriptor, { id: path })
  const result = compileTemplate({ source: descriptor.template.content, filename, id: path })
  assert.deepEqual(result.errors, [], `template compile: ${path}`)
}
const workspace = read('../src/components/MeetingWorkspace.vue')
assert.equal(workspace.includes('/intercom/calls'), false)
assert.equal(workspace.includes('requestIntercom'), false)
assert.equal(workspace.includes('<EdgeMediaMonitor'), true)
assert.equal(workspace.includes('<LiveKitStudio'), true)
console.log(`closeout checks passed: terminal states, telemetry freshness, dispatch rules, HTTP errors, demo API guard, ${components.length} Vue SFCs; not an App binary or device test`)
