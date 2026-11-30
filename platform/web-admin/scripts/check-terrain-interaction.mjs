import assert from 'node:assert/strict'
import * as C from 'cesium'
import { createTerrainCache } from '../src/utils/terrainCache.js'
import { configureTerrainCamera, orbitAngles } from '../src/utils/terrainCamera.js'
import { declutterPlaces, parsePlaces, placesInBounds } from '../src/utils/mapPlaces.js'
import yandangPlaces from '../src/utils/yandangPlaces.js'
import { bufferedRegion, DEMO_REGION } from '../src/utils/taskRegion.js'
import { openTerrainProvider } from '../src/utils/terrainProvider.js'

let time = 0
const cache = createTerrainCache({ maxEntries: 2, ttl: 100, now: () => time })
const heights = new Float32Array([100, 200])
cache.set('a', heights); heights[0] = 999
const read = cache.get('a'); assert.equal(read[0], 100); read[0] = 555
assert.equal(cache.get('a')[0], 100, 'Cesium cannot mutate cached samples')
cache.set('b', heights); cache.get('a'); cache.set('c', heights)
assert.equal(cache.get('b'), null, 'LRU must evict oldest entry')
time = 100; assert.equal(cache.get('a'), null, 'Expired data cannot be used')
assert.throws(() => cache.set('bad', new Float32Array([NaN])))
assert.throws(() => createTerrainCache({ maxEntries: 0 }))
cache.clear(); assert.deepEqual(cache.stats(), { entries: 0, hits: 0, misses: 0, bytes: 0 })

const controller = {}; configureTerrainCamera(controller, C, true)
assert.equal(controller.enableCollisionDetection, true)
assert.equal(controller.inertiaSpin, 0)
assert.ok(controller.tiltEventTypes.includes(C.CameraEventType.RIGHT_DRAG))
assert.ok(!controller.zoomEventTypes.includes(C.CameraEventType.RIGHT_DRAG))
assert.deepEqual(orbitAngles(-30, 20), { heading: 330, pitch: -5 })
assert.deepEqual(orbitAngles(720, -120), { heading: 0, pitch: -90 })
assert.throws(() => orbitAngles(NaN, 0))

const places = parsePlaces(yandangPlaces)
assert.equal(places.length, 8)
assert.ok(placesInBounds(places, bufferedRegion(DEMO_REGION, 1000)).some(p => p.name === '百岗尖'))
assert.equal(placesInBounds(places, null).length, 0)
assert.throws(() => parsePlaces({ ...yandangPlaces, crs: 'GCJ-02' }))
assert.throws(() => parsePlaces({ type: 'FeatureCollection', features: [{ type: 'Feature', geometry: { type: 'Point', coordinates: [null, 28] }, properties: { name: '地点', source: '测绘' } }] }))
assert.throws(() => parsePlaces({ type: 'FeatureCollection', features: [{ type: 'Feature', geometry: { type: 'Point', coordinates: [121, 28] }, properties: { name: '地点' } }] }))
assert.deepEqual(declutterPlaces([{ id: 'a', name: '山峰', x: 100, y: 150, priority: 0 }, { id: 'b', name: '地标', x: 120, y: 150, priority: 2 }, { id: 'c', name: '村落', x: 600, y: 250, priority: 1 }], 800, 600), ['a', 'c'])

// Provider recreation reuses decoded DEM, but creates fresh mutable TerrainData.
const samples = new Float32Array(129 * 129).fill(200)
const shared = createTerrainCache(); shared.set('mapzen-terrarium-v1/129/0/0/0', samples)
let reused = false
const first = openTerrainProvider({ onlineAllowed: true, cache: shared, onTile: (_, stats) => { reused = stats.reused } })
const data1 = await first.provider.requestTileGeometry(0, 0, 0)
first.dispose()
const second = openTerrainProvider({ onlineAllowed: true, cache: shared })
const data2 = await second.provider.requestTileGeometry(0, 0, 0)
assert.equal(reused, true); assert.notEqual(data1, data2)
second.dispose()
console.log('Terrain interaction checks passed: camera bindings, angles, cache immutability/LRU/TTL/provider reuse, geographic source validation and label decluttering')
