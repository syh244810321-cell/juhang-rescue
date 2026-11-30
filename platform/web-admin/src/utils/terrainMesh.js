import { AttributeCompression, BoundingSphere, Cartesian2, Cartesian3, Ellipsoid, EllipsoidalOccluder, Math as CesiumMath, OrientedBoundingBox, QuantizedMeshTerrainData } from 'cesium'

// Actual DEM samples -> regular triangle mesh with ECEF surface normals.
// Interpolation changes rendering, not the source survey resolution/accuracy.
export function terrainMesh(buffer, size, rectangle, skirtHeight, childTileMask = 15) {
  if (buffer.length !== size * size || size < 2 || size > 255) throw new Error('地形网格尺寸无效')
  const count = buffer.length, vertices = new Uint16Array(count * 3), normals = new Uint8Array(count * 2), positions = new Array(count)
  let minimumHeight = Infinity, maximumHeight = -Infinity
  for (const height of buffer) { if (!Number.isFinite(height)) throw new Error('高程包含无效值'); minimumHeight = Math.min(minimumHeight, height); maximumHeight = Math.max(maximumHeight, height) }
  const span = Math.max(.01, maximumHeight - minimumHeight)
  // Web-Mercator PNG rows are equally spaced in Mercator Y, not latitude.
  const mercator = lat => Math.log(Math.tan(Math.PI / 4 + lat / 2))
  const northY = mercator(rectangle.north), southY = mercator(rectangle.south)
  for (let y = 0; y < size; y++) for (let x = 0; x < size; x++) {
    const i = y * size + x, longitude = rectangle.west + x / (size - 1) * (rectangle.east - rectangle.west)
    const latitude = 2 * Math.atan(Math.exp(northY + y / (size - 1) * (southY - northY))) - Math.PI / 2
    vertices[i] = Math.round(x / (size - 1) * 32767)
    vertices[count + i] = Math.round((latitude - rectangle.south) / (rectangle.north - rectangle.south) * 32767)
    vertices[2 * count + i] = Math.round((buffer[i] - minimumHeight) / span * 32767)
    positions[i] = Cartesian3.fromRadians(longitude, latitude, buffer[i])
  }
  const east = new Cartesian3(), north = new Cartesian3(), normal = new Cartesian3(), encoded = new Cartesian2()
  for (let y = 0; y < size; y++) for (let x = 0; x < size; x++) {
    const i = y * size + x
    Cartesian3.subtract(positions[y * size + Math.min(size - 1, x + 1)], positions[y * size + Math.max(0, x - 1)], east)
    Cartesian3.subtract(positions[Math.max(0, y - 1) * size + x], positions[Math.min(size - 1, y + 1) * size + x], north)
    Cartesian3.cross(east, north, normal)
    if (Cartesian3.magnitudeSquared(normal) < 1e-12) Ellipsoid.WGS84.geodeticSurfaceNormal(positions[i], normal)
    else Cartesian3.normalize(normal, normal)
    AttributeCompression.octEncode(normal, encoded)
    normals[2 * i] = encoded.x; normals[2 * i + 1] = encoded.y
  }
  const indices = new Uint16Array((size - 1) ** 2 * 6)
  let index = 0
  for (let y = 0; y < size - 1; y++) for (let x = 0; x < size - 1; x++) {
    const nw = y * size + x, sw = nw + size
    indices.set([nw, sw, nw + 1, nw + 1, sw, sw + 1], index); index += 6
  }
  const boundingSphere = BoundingSphere.fromPoints(positions)
  const occluder = new EllipsoidalOccluder(Ellipsoid.WGS84)
  const horizonOcclusionPoint = occluder.computeHorizonCullingPointPossiblyUnderEllipsoid(boundingSphere.center, positions, minimumHeight)
    || Ellipsoid.WGS84.transformPositionToScaledSpace(boundingSphere.center)
  const edge = mapper => Array.from({ length: size }, (_, i) => mapper(i))
  return new QuantizedMeshTerrainData({ quantizedVertices: vertices, indices, encodedNormals: normals, minimumHeight, maximumHeight,
    boundingSphere, horizonOcclusionPoint,
    orientedBoundingBox: rectangle.east - rectangle.west <= CesiumMath.PI ? OrientedBoundingBox.fromRectangle(rectangle, minimumHeight, maximumHeight) : undefined,
    westIndices: edge(i => i * size), eastIndices: edge(i => i * size + size - 1), northIndices: edge(i => i), southIndices: edge(i => (size - 1) * size + i),
    westSkirtHeight: skirtHeight, eastSkirtHeight: skirtHeight, northSkirtHeight: skirtHeight, southSkirtHeight: skirtHeight, childTileMask,
  })
}
