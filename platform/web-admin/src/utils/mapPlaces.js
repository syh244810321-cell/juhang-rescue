import { containsPosition } from './taskRegion.js'

// RFC 7946 GeoJSON uses WGS84 [longitude, latitude]. Reject projected/GCJ data.
export function parsePlaces(data) {
  if (data?.type !== 'FeatureCollection' || !Array.isArray(data.features) || data.features.length > 2000) throw new Error('需要不超过 2000 个点的 GeoJSON FeatureCollection')
  if (data.crs || (data.coordinateSystem && data.coordinateSystem !== 'WGS84')) throw new Error('请先转换为 WGS84 GeoJSON，不能直接使用投影或 GCJ-02 坐标')
  const source = typeof data.source === 'string' ? data.source.trim().slice(0, 200) : ''
  return data.features.map((feature, index) => {
    const p = feature?.properties || {}, coordinates = feature?.geometry?.coordinates
    if (feature?.type !== 'Feature' || feature.geometry?.type !== 'Point' || !Array.isArray(coordinates) || coordinates.length < 2 || coordinates.slice(0, 2).some(n => typeof n !== 'number' || !Number.isFinite(n)) || Math.abs(coordinates[0]) > 180 || Math.abs(coordinates[1]) > 85) throw new Error(`第 ${index + 1} 个地名不是有效 WGS84 点`)
    const name = typeof p.name === 'string' ? p.name.trim() : ''
    const attribution = typeof p.source === 'string' ? p.source.trim().slice(0, 200) : source
    if (!name || name.length > 80 || !attribution) throw new Error(`第 ${index + 1} 个地名缺少名称或来源`)
    const kind = ['peak', 'settlement', 'landmark'].includes(p.kind) ? p.kind : 'landmark'
    const url = typeof p.sourceUrl === 'string' && /^https?:\/\//i.test(p.sourceUrl) ? p.sourceUrl.slice(0, 500) : ''
    return { id: `place-${index}`, name, longitude: coordinates[0], latitude: coordinates[1], kind, source: attribution, sourceUrl: url }
  })
}

export function placesInBounds(places, bounds) {
  return bounds ? places.filter(place => containsPosition(bounds, place)) : []
}

// Priority + screen-space collision boxes, independent from mutable Cesium labels.
export function declutterPlaces(candidates, width, height, limit = 12) {
  const accepted = [], boxes = []
  for (const item of [...candidates].sort((a, b) => (a.priority ?? 9) - (b.priority ?? 9))) {
    if (!Number.isFinite(item.x) || !Number.isFinite(item.y)) continue
    const half = Math.max(38, item.name.length * 7 + 10), box = { left: item.x - half, right: item.x + half, top: item.y - 40, bottom: item.y + 4 }
    if (box.left < 8 || box.right > width - 8 || box.top < 82 || box.bottom > height - 48) continue
    if (boxes.some(b => box.left < b.right + 12 && box.right > b.left - 12 && box.top < b.bottom + 8 && box.bottom > b.top - 8)) continue
    accepted.push(item.id); boxes.push(box)
    if (accepted.length >= limit) break
  }
  return accepted
}
