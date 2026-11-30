const A = 6378245.0
const EE = 0.00669342162296594323

export function isOutsideChina(longitude, latitude) {
  return longitude < 72.004 || longitude > 137.8347 || latitude < 0.8293 || latitude > 55.8271
}

function transformLatitude(x, y) {
  let result = -100 + 2 * x + 3 * y + 0.2 * y * y + 0.1 * x * y + 0.2 * Math.sqrt(Math.abs(x))
  result += (20 * Math.sin(6 * x * Math.PI) + 20 * Math.sin(2 * x * Math.PI)) * 2 / 3
  result += (20 * Math.sin(y * Math.PI) + 40 * Math.sin(y / 3 * Math.PI)) * 2 / 3
  result += (160 * Math.sin(y / 12 * Math.PI) + 320 * Math.sin(y * Math.PI / 30)) * 2 / 3
  return result
}

function transformLongitude(x, y) {
  let result = 300 + x + 2 * y + 0.1 * x * x + 0.1 * x * y + 0.1 * Math.sqrt(Math.abs(x))
  result += (20 * Math.sin(6 * x * Math.PI) + 20 * Math.sin(2 * x * Math.PI)) * 2 / 3
  result += (20 * Math.sin(x * Math.PI) + 40 * Math.sin(x / 3 * Math.PI)) * 2 / 3
  result += (150 * Math.sin(x / 12 * Math.PI) + 300 * Math.sin(x / 30 * Math.PI)) * 2 / 3
  return result
}

function offset(longitude, latitude) {
  let latitudeOffset = transformLatitude(longitude - 105, latitude - 35)
  let longitudeOffset = transformLongitude(longitude - 105, latitude - 35)
  const radians = latitude / 180 * Math.PI
  let magic = Math.sin(radians)
  magic = 1 - EE * magic * magic
  const sqrtMagic = Math.sqrt(magic)
  latitudeOffset = latitudeOffset * 180 / ((A * (1 - EE)) / (magic * sqrtMagic) * Math.PI)
  longitudeOffset = longitudeOffset * 180 / (A / sqrtMagic * Math.cos(radians) * Math.PI)
  return { longitudeOffset, latitudeOffset }
}

/** 将设备上报的 WGS84 坐标转换为高德 JS API 使用的 GCJ-02。 */
export function wgsToGcj(longitude, latitude) {
  if (isOutsideChina(longitude, latitude)) return { lng: longitude, lat: latitude }
  const { longitudeOffset, latitudeOffset } = offset(longitude, latitude)
  return { lng: longitude + longitudeOffset, lat: latitude + latitudeOffset }
}

/** GCJ-02 的近似反算；仅用于用户在高德底图上绘制围栏后的 WGS84 持久化。 */
export function gcjToWgs(longitude, latitude) {
  if (isOutsideChina(longitude, latitude)) return { lng: longitude, lat: latitude }
  const { longitudeOffset, latitudeOffset } = offset(longitude, latitude)
  return { lng: longitude - longitudeOffset, lat: latitude - latitudeOffset }
}
