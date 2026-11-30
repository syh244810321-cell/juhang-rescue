import assert from 'node:assert/strict'
import { AttributeCompression, Cartesian2, Cartesian3, Ellipsoid, Rectangle } from 'cesium'
import { DEMO_REGION, boundsFromCorners, bufferedRegion, containsPosition, fenceRegion, regionDimensions, regionFence, validateRegion } from '../src/utils/taskRegion.js'
import { terrainMesh } from '../src/utils/terrainMesh.js'
import { openTerrainProvider } from '../src/utils/terrainProvider.js'

const r = validateRegion(DEMO_REGION), d = regionDimensions(r)
assert.ok(d.width > 4000 && d.width < 4500 && d.height > 4500 && d.height < 4800)
assert.deepEqual(fenceRegion({ ...regionFence('搜救区', r), pointsJson: JSON.stringify(regionFence('搜救区', r).points) }), r)
assert.ok(bufferedRegion(r, 1000).west < r.west && bufferedRegion(r, 1000).north > r.north)
assert.equal(containsPosition(r, { longitude: r.west, latitude: r.south }), true)
assert.equal(containsPosition(r, { longitude: 120, latitude: 28 }), false)
assert.deepEqual(boundsFromCorners({ longitude: r.east, latitude: r.north }, { longitude: r.west, latitude: r.south }), r)
for (const invalid of [{ ...r, west: '' }, { ...r, north: NaN }, { ...r, east: r.west }, { ...r, east: 179 }, { ...r, north: r.south + .000001 }]) assert.throws(() => validateRegion(invalid))
assert.equal(fenceRegion({ shapeType: 'POLYGON', pointsJson: '[[120,28],[null,28],[121,29]]' }), null)
const circle = fenceRegion({ shapeType: 'CIRCLE', longitude: 121, latitude: 28, radiusMeters: 1000 })
assert.ok(Math.abs(regionDimensions(circle).width - 2000) < .1)
assert.throws(() => openTerrainProvider({ demoMode: true }), /授权/)
const provider = openTerrainProvider({ onlineAllowed: true, getBounds: () => r }).provider
assert.equal(provider.getTileDataAvailable(0, 0, 16), false)
assert.equal(provider.getTileDataAvailable(0, 0, 12), false, 'Outside region cannot request distant detailed tiles')
assert.equal(provider.hasVertexNormals, true)
const rectangle = Rectangle.fromDegrees(121, 28, 121.01, 28.01)
const flat = terrainMesh(new Float32Array(9).fill(200), 3, rectangle, 10)
assert.ok(Math.abs(flat.interpolateHeight(rectangle, (rectangle.west + rectangle.east) / 2, (rectangle.south + rectangle.north) / 2) - 200) < .01)
const encoded = flat._encodedNormals
const normal = AttributeCompression.octDecode(encoded[8], encoded[9], new Cartesian3())
const expected = Ellipsoid.WGS84.geodeticSurfaceNormal(Cartesian3.fromDegrees(121.005, 28.005), new Cartesian3())
assert.ok(Cartesian3.dot(normal, expected) > .999, 'Flat patch normal should point out of the Earth, not inward')
const slope = terrainMesh(new Float32Array([0, 250, 500, 0, 250, 500, 0, 250, 500]), 3, rectangle, 10)
const tilted = AttributeCompression.octDecode(slope._encodedNormals[8], slope._encodedNormals[9], new Cartesian3())
assert.ok(Cartesian3.dot(tilted, expected) < .98, 'Real slope must change the lighting normal')
assert.ok(Math.abs(slope.interpolateHeight(rectangle, rectangle.west, rectangle.south)) < .1)
assert.ok(Math.abs(slope.interpolateHeight(rectangle, rectangle.east, rectangle.north) - 500) < .1)
assert.throws(() => terrainMesh(new Float32Array([NaN, 0, 0, 0]), 2, rectangle, 10), /无效/)
console.log('Task-region checks passed: validation, fence roundtrip, buffer, bounds, online consent, DEM heights and outward/slope normals')
