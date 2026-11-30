import { computed, ref } from 'vue'

const apiBase = import.meta.env.VITE_API_BASE || `${window.location.origin}/api`
const storageKey = 'rescue-command-web-session'
// 本地演示必须显式开启，避免把浏览器内置账号误用于生产环境。
const demoAuthEnabled = import.meta.env.VITE_DEMO_AUTH === 'true'
const demoAccount = import.meta.env.VITE_DEMO_ACCOUNT || 'demo-admin'
const demoPassword = import.meta.env.VITE_DEMO_PASSWORD || 'rescue-demo-2026'

function readSession() {
  try {
    const raw = window.sessionStorage.getItem(storageKey)
    if (!raw) return null
    const value = JSON.parse(raw)
    if (!value?.token || !value?.expiresAt || new Date(value.expiresAt) <= new Date()) {
      window.sessionStorage.removeItem(storageKey)
      return null
    }
    return value
  } catch {
    return null
  }
}

const session = ref(null)
const authReady = ref(false)
const isAuthenticated = computed(() => Boolean(session.value?.token))
const username = computed(() => session.value?.username || '')

function errorMessage(response) {
  return response.json()
    .then(body => body?.message || `登录失败（${response.status}）`)
    .catch(() => `登录失败（${response.status}）`)
}

export function getSessionToken() {
  return session.value?.token || null
}

// App 端 web-view/iframe 打开网页会议室时，把已有登录 token 透传进来，
// 让网页端在 handoff 免登录入会后仍能调用 /auth/accounts 等需登录的接口。
export function injectSessionToken(token, username) {
  if (!token) return
  const nextSession = {
    token,
    username: username || '',
    expiresAt: new Date(Date.now() + 8 * 60 * 60 * 1000).toISOString(),
  }
  session.value = nextSession
  try { window.sessionStorage.setItem(storageKey, JSON.stringify(nextSession)) } catch {}
}

export function useAuth() {
  async function restoreSession() {
    const stored = readSession()
    if (!stored) {
      authReady.value = true
      return
    }
    if (stored.mode === 'demo' && demoAuthEnabled) {
      session.value = stored
      authReady.value = true
      return
    }
    try {
      const response = await fetch(`${apiBase}/auth/session`, {
        headers: { Authorization: `Bearer ${stored.token}` },
      })
      if (!response.ok) throw new Error('expired')
      const verified = await response.json()
      session.value = { ...stored, username: verified.username || stored.username }
    } catch {
      window.sessionStorage.removeItem(storageKey)
      session.value = null
    } finally {
      authReady.value = true
    }
  }

  async function login(account, password) {
    if (demoAuthEnabled) {
      if (account.trim() !== demoAccount || password !== demoPassword) {
        throw new Error('演示账号或密码不正确')
      }
      const nextSession = {
        token: 'local-demo-session',
        username: '演示指挥员',
        mode: 'demo',
        expiresAt: new Date(Date.now() + 8 * 60 * 60 * 1000).toISOString(),
      }
      session.value = nextSession
      window.sessionStorage.setItem(storageKey, JSON.stringify(nextSession))
      return
    }
    const response = await fetch(`${apiBase}/auth/login`, {
      method: 'POST',
      headers: { 'content-type': 'application/json' },
      body: JSON.stringify({ username: account.trim(), password }),
    })
    if (!response.ok) throw new Error(await errorMessage(response))

    const nextSession = await response.json()
    if (!nextSession?.token || !nextSession?.expiresAt) throw new Error('登录响应无效，请稍后重试')
    session.value = nextSession
    window.sessionStorage.setItem(storageKey, JSON.stringify(nextSession))
  }

  async function logout() {
    const token = getSessionToken()
    try {
      if (token && session.value?.mode !== 'demo') {
        await fetch(`${apiBase}/auth/logout`, { method: 'POST', headers: { Authorization: `Bearer ${token}` } })
      }
    } finally {
      session.value = null
      window.sessionStorage.removeItem(storageKey)
    }
  }

  async function register(account, password) {
    const response = await fetch(`${apiBase}/auth/register`, {
      method: 'POST',
      headers: { 'content-type': 'application/json' },
      body: JSON.stringify({ username: account.trim(), password }),
    })
    if (!response.ok) throw new Error(await errorMessage(response))
  }

  return { isAuthenticated, authReady, username, restoreSession, login, logout, register }
}
