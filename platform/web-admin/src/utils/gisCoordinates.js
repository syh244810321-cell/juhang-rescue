import { gcjToWgs, wgsToGcj } from './coordinates.js'

export function validPosition(row) {
  if (row?.longitude == null || row?.latitude == null || row.longitude === '' || row.latitude === '') return false
  const lng = Number(row.longitude), lat = Number(row.latitude)
  return Number.isFinite(lng) && Number.isFinite(lat) && Math.abs(lng) <= 180 && Math.abs(lat) <= 85.05112878 && !(lng === 0 && lat === 0)
}
// Historical navigation protocol is GCJ-02. All Cesium entities use WGS84.
export function destinationToWgs(row) {
  if (!validPosition(row)) return null
  const point = gcjToWgs(Number(row.longitude), Number(row.latitude))
  return { longitude: point.lng, latitude: point.lat }
}
export function pickedDestination(longitude, latitude) {
  if (!validPosition({ longitude, latitude })) throw new Error('目的地坐标无效')
  const point = wgsToGcj(Number(longitude), Number(latitude))
  return { longitude: point.lng, latitude: point.lat, coordinateSystem: 'GCJ-02' }
}
export function fencePoints(fence) {
  try {
    const points = JSON.parse(fence.pointsJson || '[]')
    return Array.isArray(points) && points.every(p => Array.isArray(p) && validPosition({ longitude: p[0], latitude: p[1] })) ? points.map(p => [Number(p[0]), Number(p[1])]) : []
  } catch { return [] }
}
export function terrariumHeight(r, g, b) { return r * 256 + g + b / 256 - 32768 }

// PNG pixel centres -> regular vertex grid; source interpolation does not add accuracy.
export function decodeTerrarium(rgba, width, height, size = 129) {
  if (width < 2 || height < 2 || rgba.length !== width * height * 4 || size < 2) throw new Error('高程瓦片尺寸无效')
  const out = new Float32Array(size * size)
  const at = (x, y) => { const i = (y * width + x) * 4; if (rgba[i + 3] !== 255) throw new Error('高程瓦片包含无效像素'); return terrariumHeight(rgba[i], rgba[i + 1], rgba[i + 2]) }
  for (let y = 0; y < size; y++) for (let x = 0; x < size; x++) {
    const sx = x / (size - 1) * (width - 1), sy = y / (size - 1) * (height - 1)
    const x0 = Math.floor(sx), y0 = Math.floor(sy), x1 = Math.min(x0 + 1, width - 1), y1 = Math.min(y0 + 1, height - 1)
    const a = sx - x0, b = sy - y0
    out[y * size + x] = (1 - b) * ((1 - a) * at(x0, y0) + a * at(x1, y0)) + b * ((1 - a) * at(x0, y1) + a * at(x1, y1))
  }
  return out
}
