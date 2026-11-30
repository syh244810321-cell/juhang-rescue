// Shared business rules. A presence heartbeat is not a telemetry timestamp.
export function isTerminal(status) {
  return ['RESOLVED', 'FALSE_ALARM', 'CANCELLED'].includes(status)
}

export function canDispatchEvent(event) {
  return Boolean(event && ['ACKNOWLEDGED', 'DISPATCHED', 'IN_PROGRESS'].includes(event.status))
}

export function hasValidPosition(item) {
  if (item?.latitude == null || item?.longitude == null) return false
  const lat = Number(item.latitude), lng = Number(item.longitude)
  return Number.isFinite(lat) && Number.isFinite(lng) && Math.abs(lat) <= 90 && Math.abs(lng) <= 180 && (lat !== 0 || lng !== 0)
}

export function buildDeviceRows(latest = [], presence = [], events = [], now = Date.now()) {
  const latestById = new Map(latest.map(item => [item.deviceId, item]))
  const presenceById = new Map(presence.map(item => [item.deviceId, item]))
  const ids = new Set([...latestById.keys(), ...presenceById.keys()])
  return [...ids].map(deviceId => {
    const telemetry = latestById.get(deviceId) || { deviceId }
    const heartbeat = presenceById.get(deviceId)
    const telemetryAt = telemetry.timestamp || telemetry.reportedAt || null
    const timestamp = telemetryAt ? new Date(telemetryAt).getTime() : NaN
    const ageSeconds = Number.isFinite(timestamp) ? Math.max(0, Math.floor((now - timestamp) / 1000)) : null
    const online = heartbeat?.status === 'ONLINE'
    const dataFreshness = ageSeconds == null ? 'NO_TELEMETRY' : ageSeconds <= 60 ? 'FRESH' : 'STALE'
    return { ...telemetry, deviceId, online, lastSeenAt: heartbeat?.lastSeenAt || null,
      telemetryAt, ageSeconds, dataFreshness, stale: dataFreshness !== 'FRESH',
      sos: events.some(event => event.deviceId === deviceId && event.type === 'SOS' && !isTerminal(event.status)) }
  })
}
