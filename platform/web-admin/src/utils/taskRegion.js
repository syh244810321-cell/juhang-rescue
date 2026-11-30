import { fencePoints, validPosition } from './gisCoordinates.js'

// WGS84 task extents. These are map working areas, never a route-safety claim.
export const DEMO_REGION = Object.freeze({ west: 121.007, south: 28.356, east: 121.051, north: 28.398 })
const METRES_PER_DEGREE = 111320
export function validateRegion(value) {
  const keys = ['west', 'south', 'east', 'north']
  if (!value || keys.some(key => value[key] == null || value[key] === '' || !Number.isFinite(Number(value[key])))) throw new Error('请填写完整的 WGS84 范围坐标')
  const region = Object.fromEntries(keys.map(key => [key, Number(value[key])]))
  if (!validPosition({ longitude: region.west, latitude: region.south }) || !validPosition({ longitude: region.east, latitude: region.north }) || region.west >= region.east || region.south >= region.north) throw new Error('范围无效：西边界须小于东边界，南边界须小于北边界；不支持跨日期变更线')
  const dimensions = regionDimensions(region)
  if (Math.min(dimensions.width, dimensions.height) < 100 || Math.max(dimensions.width, dimensions.height) > 50000) throw new Error('任务区域每边请控制在 100 米至 50 公里之间')
  return region
}
export function regionDimensions(region) {
  return { width: (region.east - region.west) * METRES_PER_DEGREE * Math.cos((region.north + region.south) / 2 * Math.PI / 180), height: (region.north - region.south) * METRES_PER_DEGREE }
}
export function regionCentre(region) { return { longitude: (region.west + region.east) / 2, latitude: (region.south + region.north) / 2 } }
export function bufferedRegion(region, metres = 1000) {
  const buffer = Math.min(5000, Math.max(0, Number(metres) || 0))
  const dy = buffer / METRES_PER_DEGREE, dx = dy / Math.max(.09, Math.cos(regionCentre(region).latitude * Math.PI / 180))
  return { west: Math.max(-180, region.west - dx), south: Math.max(-85, region.south - dy), east: Math.min(180, region.east + dx), north: Math.min(85, region.north + dy) }
}
export function containsPosition(region, point) {
  return validPosition(point) && Number(point.longitude) >= region.west && Number(point.longitude) <= region.east && Number(point.latitude) >= region.south && Number(point.latitude) <= region.north
}
export function regionsIntersect(a, b) { return a.west <= b.east && a.east >= b.west && a.south <= b.north && a.north >= b.south }
export function fenceRegion(fence) {
  if (!fence) return null
  if (fence.shapeType === 'POLYGON') {
    const points = fencePoints(fence)
    if (points.length < 3) return null
    const result = { west: Math.min(...points.map(p => p[0])), east: Math.max(...points.map(p => p[0])), south: Math.min(...points.map(p => p[1])), north: Math.max(...points.map(p => p[1])) }
    return result.east > result.west && result.north > result.south ? result : null
  }
  if (!validPosition(fence) || !(Number(fence.radiusMeters) > 0)) return null
  const dy = Number(fence.radiusMeters) / METRES_PER_DEGREE, dx = dy / Math.max(.09, Math.cos(Number(fence.latitude) * Math.PI / 180))
  return { west: Number(fence.longitude) - dx, east: Number(fence.longitude) + dx, south: Number(fence.latitude) - dy, north: Number(fence.latitude) + dy }
}
export function regionFence(name, bounds) {
  const r = validateRegion(bounds)
  if (!String(name || '').trim()) throw new Error('请输入任务区域名称')
  return { name: String(name).trim().slice(0, 80), type: 'MISSION', shapeType: 'POLYGON', points: [[r.west, r.south], [r.east, r.south], [r.east, r.north], [r.west, r.north]], active: true }
}
export function boundsFromCorners(a, b) {
  if (!validPosition(a) || !validPosition(b)) throw new Error('请在地面选择两个有效角点')
  return validateRegion({ west: Math.min(a.longitude, b.longitude), east: Math.max(a.longitude, b.longitude), south: Math.min(a.latitude, b.latitude), north: Math.max(a.latitude, b.latitude) })
}
