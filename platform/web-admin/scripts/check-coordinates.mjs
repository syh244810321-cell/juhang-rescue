import assert from 'node:assert/strict'
import { gcjToWgs, isOutsideChina, wgsToGcj } from '../src/utils/coordinates.js'

function closeTo(actual, expected, tolerance, label) {
  assert.ok(Math.abs(actual - expected) <= tolerance, `${label}: expected ${expected}, got ${actual}`)
}

const hangzhouWgs = { lng: 120.15507, lat: 30.27415 }
const hangzhouGcj = wgsToGcj(hangzhouWgs.lng, hangzhouWgs.lat)
assert.equal(isOutsideChina(hangzhouWgs.lng, hangzhouWgs.lat), false)
assert.ok(Math.abs(hangzhouGcj.lng - hangzhouWgs.lng) > 0.001, '境内坐标应发生 GCJ-02 偏移')
assert.ok(Math.abs(hangzhouGcj.lat - hangzhouWgs.lat) > 0.001, '境内坐标应发生 GCJ-02 偏移')

const roundTrip = gcjToWgs(hangzhouGcj.lng, hangzhouGcj.lat)
closeTo(roundTrip.lng, hangzhouWgs.lng, 0.00002, '经度往返误差')
closeTo(roundTrip.lat, hangzhouWgs.lat, 0.00002, '纬度往返误差')

const paris = { lng: 2.3522, lat: 48.8566 }
assert.equal(isOutsideChina(paris.lng, paris.lat), true)
assert.deepEqual(wgsToGcj(paris.lng, paris.lat), { lng: paris.lng, lat: paris.lat })
assert.deepEqual(gcjToWgs(paris.lng, paris.lat), { lng: paris.lng, lat: paris.lat })

console.log('coordinate checks passed: China conversion, round trip, and outside-China passthrough')
