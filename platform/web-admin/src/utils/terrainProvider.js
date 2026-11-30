import { Credit, Event, HeightmapTerrainData, TerrainProvider, WebMercatorTilingScheme, Math as CesiumMath } from 'cesium'
import { decodeTerrarium } from './gisCoordinates.js'
import { terrainMesh } from './terrainMesh.js'
import { regionsIntersect } from './taskRegion.js'
import { publicTerrainCache } from './terrainCache.js'

// Bounded, cancellable real DEM loading. No fabricated zero-height tiles on failure.
export function openTerrainProvider({ onlineAllowed = false, getBounds, onTile, onError, cache = publicTerrainCache }) {
  if (onlineAllowed !== true) throw new Error('请先手动授权公共地形服务')
  const controllers = new Set()
  let disposed = false, pending = 0
  const tilingScheme = new WebMercatorTilingScheme()
  const levelZeroError = TerrainProvider.getEstimatedLevelZeroGeometricErrorForAHeightmap(tilingScheme.ellipsoid, 129, tilingScheme.getNumberOfXTilesAtLevel(0))
  const available = (x, y, level) => {
    if (level > 15) return false
    const bounds = getBounds?.()
    if (!bounds) return true
    const r = tilingScheme.tileXYToRectangle(x, y, level)
    return regionsIntersect(bounds, { west: CesiumMath.toDegrees(r.west), south: CesiumMath.toDegrees(r.south), east: CesiumMath.toDegrees(r.east), north: CesiumMath.toDegrees(r.north) })
  }
  const provider = {
    tilingScheme, errorEvent: new Event(), hasVertexNormals: true, hasWaterMask: false, availability: undefined,
    getLevelMaximumGeometricError: level => levelZeroError / 2 ** level,
    credit: new Credit('<a href="https://github.com/tilezen/joerd/blob/master/docs/attribution.md" target="_blank" rel="noopener noreferrer">Terrain: Mapzen / USGS / NOAA / source credits</a>', true),
  }
  provider.getTileDataAvailable = available
  provider.loadTileDataAvailability = () => undefined
  provider.requestTileGeometry = (x, y, level) => {
    if (disposed || pending >= 4 || !available(x, y, level)) return undefined
    const controller = new AbortController()
    controllers.add(controller); pending++
    const timeout = setTimeout(() => controller.abort(), 15000)
    return (async () => {
      let bitmap
      try {
        const key = `mapzen-terrarium-v1/129/${level}/${x}/${y}`
        let buffer = cache.get(key)
        const reused = Boolean(buffer)
        if (!buffer) {
          const response = await fetch(`https://elevation-tiles-prod.s3.amazonaws.com/terrarium/${level}/${x}/${y}.png`, { signal: controller.signal })
          if (!response.ok) throw new Error(`DEM HTTP ${response.status}`)
          bitmap = await createImageBitmap(await response.blob(), { colorSpaceConversion: 'none', premultiplyAlpha: 'none' })
          if (disposed) throw new Error('地形加载已取消')
          const canvas = document.createElement('canvas'); canvas.width = bitmap.width; canvas.height = bitmap.height
          const context = canvas.getContext('2d', { willReadFrequently: true })
          context.drawImage(bitmap, 0, 0)
          buffer = decodeTerrarium(context.getImageData(0, 0, bitmap.width, bitmap.height).data, bitmap.width, bitmap.height, 129)
          cache.set(key, buffer)
        }
        if (disposed) throw new Error('地形加载已取消')
        let childTileMask = 0
        for (const [dx, dy, bit] of [[0, 1, 1], [1, 1, 2], [0, 0, 4], [1, 0, 8]]) if (available(x * 2 + dx, y * 2 + dy, level + 1)) childTileMask |= bit
        // Coarse Mercator tiles span hemispheres; quantized local ENU meshes are
        // inappropriate there. Keep Cesium's globe-safe heightmap tessellation.
        const mesh = level < 6 ? new HeightmapTerrainData({ buffer, width: 129, height: 129, childTileMask }) : terrainMesh(buffer, 129, tilingScheme.tileXYToRectangle(x, y, level), Math.min(1000, provider.getLevelMaximumGeometricError(level) * 5), childTileMask)
        onTile?.(level, { reused, ...cache.stats() })
        return mesh
      } catch (error) { if (!disposed) onError?.(error); throw error }
      finally { bitmap?.close(); clearTimeout(timeout); controllers.delete(controller); pending-- }
    })()
  }
  return { provider, dispose() { disposed = true; for (const controller of controllers) controller.abort(); controllers.clear() } }
}
