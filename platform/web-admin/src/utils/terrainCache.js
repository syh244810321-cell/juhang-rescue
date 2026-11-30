// RAM-only DEM samples, shared across provider instances in this tab. TerrainData
// itself is not cached: Cesium consumes its buffers and changes child masks.
export function createTerrainCache({ maxEntries = 96, ttl = 3600000, now = Date.now } = {}) {
  if (!Number.isInteger(maxEntries) || maxEntries < 1 || !Number.isFinite(ttl) || ttl <= 0 || typeof now !== 'function') throw new Error('无效缓存配置')
  const entries = new Map()
  let hits = 0, misses = 0
  return {
    get(key) {
      const item = entries.get(key)
      if (!item || now() - item.at >= ttl) { entries.delete(key); misses++; return null }
      entries.delete(key); entries.set(key, item); hits++
      return item.buffer.slice()
    },
    set(key, buffer) {
      if (!(buffer instanceof Float32Array) || !buffer.length || !buffer.every(Number.isFinite)) throw new Error('不能缓存无效高程')
      entries.delete(key); entries.set(key, { buffer: buffer.slice(), at: now() })
      while (entries.size > maxEntries) entries.delete(entries.keys().next().value)
    },
    stats() { return { entries: entries.size, hits, misses, bytes: [...entries.values()].reduce((s, x) => s + x.buffer.byteLength, 0) } },
    clear() { entries.clear(); hits = 0; misses = 0 },
  }
}
export const publicTerrainCache = createTerrainCache()
