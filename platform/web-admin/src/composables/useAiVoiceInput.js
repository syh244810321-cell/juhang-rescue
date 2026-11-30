import { ref } from 'vue'

// The first web voice-input version intentionally uses the browser's Chinese
// speech recognizer. It keeps microphone audio out of our backend and avoids
// adding another cloud key or a long-lived audio stream. The user must hold
// the button; we never start listening in the background.
const Recognition = typeof window !== 'undefined'
  ? (window.SpeechRecognition || window.webkitSpeechRecognition)
  : null

const supported = Boolean(Recognition)
const listening = ref(false)
const transcript = ref('')
const interim = ref('')
const error = ref('')

let recognition = null
let finalText = ''
let stopResolver = null
let stopTimer = null

function resolveStop(value = '') {
  if (stopTimer) window.clearTimeout(stopTimer)
  stopTimer = null
  const resolve = stopResolver
  stopResolver = null
  resolve?.(value)
}

function createRecognition() {
  if (!Recognition || recognition) return recognition
  recognition = new Recognition()
  recognition.lang = 'zh-CN'
  recognition.continuous = true
  recognition.interimResults = true
  recognition.maxAlternatives = 1
  recognition.onstart = () => {
    listening.value = true
    error.value = ''
  }
  recognition.onresult = event => {
    let pending = ''
    for (let index = event.resultIndex; index < event.results.length; index += 1) {
      const text = event.results[index][0]?.transcript || ''
      if (event.results[index].isFinal) finalText += text
      else pending += text
    }
    transcript.value = finalText.trim()
    interim.value = pending.trim()
  }
  recognition.onerror = event => {
    const messages = {
      'not-allowed': '浏览器没有麦克风权限，请允许当前网站使用麦克风。',
      'audio-capture': '没有检测到可用麦克风，请检查系统输入设备。',
      'no-speech': '没有听到清晰语音，请按住麦克风再说一次。',
      network: '语音识别服务暂不可用，请改用文字输入。',
    }
    error.value = messages[event.error] || '语音识别失败，请改用文字输入。'
    listening.value = false
    interim.value = ''
    resolveStop(finalText.trim())
  }
  recognition.onend = () => {
    listening.value = false
    interim.value = ''
    resolveStop(finalText.trim())
  }
  return recognition
}

function start() {
  if (!supported) {
    error.value = '当前浏览器不支持语音识别，请改用文字输入。'
    return false
  }
  const instance = createRecognition()
  if (!instance || listening.value) return Boolean(instance)
  finalText = ''
  transcript.value = ''
  interim.value = ''
  error.value = ''
  // Set this before calling start(): browsers dispatch onstart asynchronously,
  // while a very short press can already dispatch pointerup.
  listening.value = true
  try {
    instance.start()
    return true
  } catch (cause) {
    error.value = cause?.message || '无法启动麦克风，请稍后重试。'
    listening.value = false
    return false
  }
}

function stop() {
  if (!supported || !recognition || !listening.value) return Promise.resolve(finalText.trim())
  return new Promise(resolve => {
    stopResolver = resolve
    try { recognition.stop() } catch { resolveStop(finalText.trim()) }
    // Some browser versions do not fire onend after a permission/network
    // interruption. Do not leave the UI stuck in the listening state.
    stopTimer = window.setTimeout(() => {
      listening.value = false
      interim.value = ''
      resolveStop(finalText.trim())
    }, 1200)
  })
}

export function useAiVoiceInput() {
  return { supported, listening, transcript, interim, error, start, stop }
}
