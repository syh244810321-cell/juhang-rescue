const TOKEN_KEY = 'rescue_mobile_session_token'

export function getSessionToken() { return uni.getStorageSync(TOKEN_KEY) || '' }
export function hasSessionToken() { return Boolean(getSessionToken()) }
export function saveSessionToken(token) { uni.setStorageSync(TOKEN_KEY, token) }
export function clearSessionToken() { uni.removeStorageSync(TOKEN_KEY) }

// 从 JWT payload 中解析当前用户名（优先 username，其次 sub）
export function getCurrentUsername() {
  try {
    const token = getSessionToken()
    if (!token || token.split('.').length !== 3) return ''
    const raw = token.split('.')[1]
    const normalized = raw.replace(/-/g, '+').replace(/_/g, '/')
    const pad = 4 - (normalized.length % 4)
    const base64 = normalized + (pad === 4 ? '' : '='.repeat(pad))
    let json = ''
    if (typeof atob === 'function') {
      json = decodeURIComponent(escape(atob(base64)))
    } else {
      const bytes = new Uint8Array(uni.base64ToArrayBuffer(base64))
      let str = ''
      for (let i = 0; i < bytes.length; i++) str += String.fromCharCode(bytes[i])
      json = decodeURIComponent(escape(str))
    }
    const payload = JSON.parse(json)
    return payload.username || payload.sub || payload.preferred_username || ''
  } catch {
    return ''
  }
}
