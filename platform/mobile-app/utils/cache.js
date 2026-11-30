const PREFIX = 'juhang-rescue-cache:'

export function readCache(key, fallback = null) {
  try { return uni.getStorageSync(PREFIX + key) || fallback } catch (e) { return fallback }
}

export function writeCache(key, value) {
  try { uni.setStorageSync(PREFIX + key, value); return true } catch (e) { return false }
}
