import { ref } from 'vue'
import { getSessionToken } from './useAuth.js'

const STORAGE_KEY = 'juhang.aiSpeech.enabled'
const enabled = ref(readEnabled())
const speaking = ref(false)
const error = ref('')
let currentAudio = null

function readEnabled() {
  try { return localStorage.getItem(STORAGE_KEY) === '1' } catch { return false }
}

function setEnabled(value) {
  enabled.value = Boolean(value)
  try { localStorage.setItem(STORAGE_KEY, enabled.value ? '1' : '0') } catch { /* private mode */ }
  if (!enabled.value) stop()
}

function toggle() { setEnabled(!enabled.value) }

function stop() {
  if (currentAudio) {
    currentAudio.pause()
    currentAudio.currentTime = 0
    currentAudio = null
  }
  if (typeof window !== 'undefined' && window.speechSynthesis) window.speechSynthesis.cancel()
  speaking.value = false
}

function speakWithBrowser(text) {
  if (typeof window === 'undefined' || !window.speechSynthesis) return Promise.resolve(false)
  return new Promise(resolve => {
    const utterance = new SpeechSynthesisUtterance(text)
    const voices = window.speechSynthesis.getVoices?.() || []
    utterance.voice = voices.find(item => /^zh(?:-|_)?CN/i.test(item.lang)) || voices.find(item => /^zh/i.test(item.lang)) || null
    utterance.lang = utterance.voice?.lang || 'zh-CN'
    utterance.rate = 1.04
    utterance.pitch = 1.12
    speaking.value = true
    utterance.onend = () => { speaking.value = false; resolve(true) }
    utterance.onerror = () => { speaking.value = false; resolve(false) }
    window.speechSynthesis.speak(utterance)
  })
}

async function speak(rawText) {
  // The 66-character limit belongs to the helmet's short µ-law prompt.
  // Browser speech keeps the complete AI answer; the backend applies its
  // separate web limit so longer conclusions are not cut mid-sentence here.
  const text = String(rawText || '').replace(/\s+/g, ' ').trim()
  if (!enabled.value || !text) return false
  error.value = ''
  stop()
  try {
    const headers = { 'content-type': 'application/json' }
    const token = getSessionToken()
    if (token) headers.Authorization = `Bearer ${token}`
    const controller = new AbortController()
    const timeout = window.setTimeout(() => controller.abort(), 15000)
    try {
      const response = await fetch(`${import.meta.env.VITE_API_BASE || `${window.location.origin}/api`}/ai/tts`, {
        method: 'POST', headers, body: JSON.stringify({ text }), signal: controller.signal,
      })
      const payload = await response.json().catch(() => null)
      const audioPath = payload?.audio?.url
      if (!response.ok || !audioPath) throw new Error('TTS unavailable')
      const audioUrl = new URL(audioPath, window.location.origin).toString()
      const audio = new Audio(audioUrl)
      currentAudio = audio
      audio.onplay = () => { speaking.value = true }
      audio.onended = () => { speaking.value = false; currentAudio = null }
      audio.onerror = () => { speaking.value = false; currentAudio = null }
      await audio.play()
      return true
    } finally {
      window.clearTimeout(timeout)
    }
  } catch (cause) {
    if (cause?.name === 'AbortError') cause = new Error('语音服务响应超时')
    error.value = cause?.message || '云端语音不可用，已尝试浏览器备用语音'
    speaking.value = false
    return await speakWithBrowser(text)
  }
}

export function useAiSpeech() {
  return { enabled, speaking, error, setEnabled, toggle, speak, stop }
}
