<script setup>
import { nextTick, ref, onMounted, onUnmounted } from 'vue'
import loginBackground from '../assets/login-rescue-terrain.png'
import { useAuth } from '../composables/useAuth.js'

const { login, register } = useAuth()
const demoAuthEnabled = import.meta.env.VITE_DEMO_AUTH === 'true'
const demoAccount = import.meta.env.VITE_DEMO_ACCOUNT || 'demo-admin'
const account = ref(demoAuthEnabled ? demoAccount : '')
const password = ref('')
const confirmPassword = ref('')
const mode = ref('login')
const success = ref('')
const showPassword = ref(false)
const submitting = ref(false)
const error = ref('')
const accountInput = ref(null)
const passwordInput = ref(null)
const confirmInput = ref(null)
const particleCanvas = ref(null)
let particleRaf = null
let particleTimer = null

function switchMode(next) {
  mode.value = next
  error.value = ''
  success.value = ''
  confirmPassword.value = ''
}

async function submit() {
  error.value = ''
  success.value = ''
  if (!account.value.trim()) {
    error.value = '请输入账号。'
    await nextTick()
    accountInput.value?.focus()
    return
  }
  if (!password.value) {
    error.value = '请输入密码。'
    await nextTick()
    passwordInput.value?.focus()
    return
  }
  if (mode.value === 'register' && password.value !== confirmPassword.value) {
    error.value = '两次输入的密码不一致。'
    await nextTick()
    confirmInput.value?.focus()
    return
  }

  submitting.value = true
  try {
    if (mode.value === 'register') {
      await register(account.value, password.value)
      mode.value = 'login'
      confirmPassword.value = ''
      success.value = '注册成功，请使用新账号登录。'
      await nextTick()
      passwordInput.value?.focus()
    } else {
      await login(account.value, password.value)
    }
  } catch (reason) {
    error.value = reason.message || (mode.value === 'register' ? '注册失败，请稍后重试。' : '登录失败，请稍后重试。')
    await nextTick()
    if (mode.value === 'register') confirmInput.value?.focus()
    else passwordInput.value?.focus()
  } finally {
    submitting.value = false
  }
}

function initParticles() {
  const canvas = particleCanvas.value
  if (!canvas) return
  const ctx = canvas.getContext('2d')
  let width, height
  let particles = []
  const mouse = { x: null, y: null, radius: 140 }

  function resize() {
    const dpr = Math.min(window.devicePixelRatio || 1, 2)
    width = window.innerWidth
    height = window.innerHeight
    canvas.width = width * dpr
    canvas.height = height * dpr
    canvas.style.width = width + 'px'
    canvas.style.height = height + 'px'
    ctx.setTransform(dpr, 0, 0, dpr, 0, 0)
  }

  function createParticles() {
    particles = []
    const count = Math.min(Math.floor((width * height) / 14000), 160)
    for (let i = 0; i < count; i++) {
      particles.push({
        x: Math.random() * width,
        y: Math.random() * height,
        vx: (Math.random() - 0.5) * 0.5,
        vy: (Math.random() - 0.5) * 0.5,
        size: Math.random() * 2.4 + 0.8,
        alpha: Math.random() * 0.5 + 0.25
      })
    }
  }

  function draw() {
    ctx.clearRect(0, 0, width, height)
    for (let i = 0; i < particles.length; i++) {
      const p = particles[i]
      p.x += p.vx
      p.y += p.vy
      if (p.x < 0 || p.x > width) p.vx *= -1
      if (p.y < 0 || p.y > height) p.vy *= -1

      const gradient = ctx.createRadialGradient(p.x, p.y, 0, p.x, p.y, p.size * 2.4)
      gradient.addColorStop(0, `rgba(125, 211, 252, ${p.alpha})`)
      gradient.addColorStop(1, 'rgba(125, 211, 252, 0)')
      ctx.beginPath()
      ctx.arc(p.x, p.y, p.size * 2.4, 0, Math.PI * 2)
      ctx.fillStyle = gradient
      ctx.fill()
    }

    for (let i = 0; i < particles.length; i++) {
      for (let j = i + 1; j < particles.length; j++) {
        const dx = particles[i].x - particles[j].x
        const dy = particles[i].y - particles[j].y
        const dist = Math.sqrt(dx * dx + dy * dy)
        if (dist < 140) {
          ctx.beginPath()
          ctx.strokeStyle = `rgba(125, 211, 252, ${0.22 * (1 - dist / 140)})`
          ctx.lineWidth = 0.7
          ctx.moveTo(particles[i].x, particles[i].y)
          ctx.lineTo(particles[j].x, particles[j].y)
          ctx.stroke()
        }
      }
      if (mouse.x !== null && mouse.y !== null) {
        const dx = particles[i].x - mouse.x
        const dy = particles[i].y - mouse.y
        const dist = Math.sqrt(dx * dx + dy * dy)
        if (dist < mouse.radius) {
          ctx.beginPath()
          ctx.strokeStyle = `rgba(56, 189, 248, ${0.3 * (1 - dist / mouse.radius)})`
          ctx.lineWidth = 0.9
          ctx.moveTo(particles[i].x, particles[i].y)
          ctx.lineTo(mouse.x, mouse.y)
          ctx.stroke()
        }
      }
    }
    particleRaf = requestAnimationFrame(draw)
  }

  function onMouseMove(e) {
    mouse.x = e.clientX
    mouse.y = e.clientY
    if (particleTimer) clearTimeout(particleTimer)
    particleTimer = setTimeout(() => {
      mouse.x = null
      mouse.y = null
    }, 2000)
  }

  function onMouseLeave() {
    mouse.x = null
    mouse.y = null
  }

  resize()
  createParticles()
  draw()
  window.addEventListener('resize', resize)
  canvas.addEventListener('mousemove', onMouseMove)
  canvas.addEventListener('mouseleave', onMouseLeave)

  return () => {
    cancelAnimationFrame(particleRaf)
    window.removeEventListener('resize', resize)
    canvas.removeEventListener('mousemove', onMouseMove)
    canvas.removeEventListener('mouseleave', onMouseLeave)
    if (particleTimer) clearTimeout(particleTimer)
  }
}

let cleanupParticles = null
onMounted(() => {
  cleanupParticles = initParticles()
})
onUnmounted(() => {
  if (cleanupParticles) cleanupParticles()
})
</script>

<template>
  <main class="login-page" :style="{ '--login-background': `url(${loginBackground})` }">
    <canvas ref="particleCanvas" class="particle-canvas" aria-hidden="true"></canvas>
    <div class="login-gradient-overlay" aria-hidden="true"></div>
    <div class="tech-grid" aria-hidden="true"></div>
    <div class="tech-crosshair" aria-hidden="true">
      <span class="crosshair-ring"></span>
      <span class="crosshair-ring"></span>
      <span class="crosshair-ring"></span>
    </div>
    <div class="orb orb-1" aria-hidden="true"></div>
    <div class="orb orb-2" aria-hidden="true"></div>
    <div class="orb orb-3" aria-hidden="true"></div>

    <section class="login-intro" aria-label="平台说明">
      <div class="login-brand" aria-hidden="true">
        <div class="login-brand-mark">
          <svg viewBox="0 0 48 48" fill="none">
            <path d="M24 4 41 12v11c0 10.6-6.8 18-17 21C13.8 41 7 33.6 7 23V12L24 4Z" stroke="currentColor" stroke-width="2.5"/>
            <path d="M24 15v17M15.5 23.5h17" stroke="currentColor" stroke-width="2.5" stroke-linecap="round"/>
          </svg>
        </div>
        <div class="login-brand-text">
          <span class="login-eyebrow">JUHANG RESCUE · COMMAND</span>
          <h1>炬航救援</h1>
          <p class="login-tagline">协同指挥平台</p>
        </div>
      </div>

      <div class="hero-statement">
        <h2>
          <span class="text-glow">全域感知</span>
          <span class="divider" aria-hidden="true">·</span>
          <span class="text-glow">秒级调度</span>
          <span class="divider" aria-hidden="true">·</span>
          <span class="text-glow">多端协同</span>
        </h2>
        <p class="login-description">
          融合现场态势、智能调度与实时通讯，让救援指挥更快、更准、更有力。
        </p>
      </div>

      <div class="login-status">
        <span></span>
        指挥链路待命
      </div>

      <div class="feature-grid">
        <div class="feature-card">
          <div class="feature-icon">
            <svg viewBox="0 0 24 24" fill="none" aria-hidden="true">
              <path d="M23 7l-7 5 7 5V7z" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"/>
              <rect x="1" y="5" width="15" height="14" rx="2" stroke="currentColor" stroke-width="2"/>
            </svg>
          </div>
          <div>
            <h3>实时视频</h3>
            <p>LiveKit 高清会商</p>
          </div>
        </div>
        <div class="feature-card">
          <div class="feature-icon">
            <svg viewBox="0 0 24 24" fill="none" aria-hidden="true">
              <circle cx="12" cy="12" r="10" stroke="currentColor" stroke-width="2"/>
              <path d="M12 2a15.3 15.3 0 0 1 4 10 15.3 15.3 0 0 1-4 10 15.3 15.3 0 0 1-4-10 15.3 15.3 0 0 1 4-10z" stroke="currentColor" stroke-width="2"/>
              <path d="M2 12h20" stroke="currentColor" stroke-width="2"/>
            </svg>
          </div>
          <div>
            <h3>态势感知</h3>
            <p>多源信息融合</p>
          </div>
        </div>
        <div class="feature-card">
          <div class="feature-icon">
            <svg viewBox="0 0 24 24" fill="none" aria-hidden="true">
              <path d="M12 2v4M12 18v4M4.93 4.93l2.83 2.83M16.24 16.24l2.83 2.83M2 12h4M18 12h4M4.93 19.07l2.83-2.83M16.24 7.76l2.83-2.83" stroke="currentColor" stroke-width="2" stroke-linecap="round"/>
            </svg>
          </div>
          <div>
            <h3>多端协同</h3>
            <p>Web / App 互通</p>
          </div>
        </div>
      </div>

      <div class="stats-row" aria-hidden="true">
        <div class="stat">
          <span class="stat-value">24/7</span>
          <span class="stat-label">全天候值守</span>
        </div>
        <div class="stat">
          <span class="stat-value">&lt;1s</span>
          <span class="stat-label">指令下发</span>
        </div>
        <div class="stat">
          <span class="stat-value">AES</span>
          <span class="stat-label">加密传输</span>
        </div>
      </div>
    </section>

    <section class="login-card" aria-labelledby="login-title">
      <div class="login-card-head">
        <p class="login-card-eyebrow">{{ mode === 'register' ? 'CREATE ACCOUNT' : 'AUTHORIZED ACCESS' }}</p>
        <h2 id="login-title">{{ mode === 'register' ? '注册新账号' : '登录指挥中心' }}</h2>
        <span>{{ mode === 'register' ? '创建网页登录账号，用于访问指挥中心。' : '请输入已配置的管理员账号和密码。' }}</span>
      </div>

      <form class="login-form" @submit.prevent="submit" novalidate>
        <label for="login-account">账号</label>
        <input id="login-account" ref="accountInput" v-model="account" type="text" autocomplete="username" maxlength="64" :disabled="submitting" required placeholder="请输入账号" />

        <label for="login-password">密码</label>
        <div class="password-field">
          <input id="login-password" ref="passwordInput" v-model="password" :type="showPassword ? 'text' : 'password'" autocomplete="current-password" maxlength="128" :disabled="submitting" required placeholder="请输入密码" />
          <button type="button" class="password-toggle" :aria-label="showPassword ? '隐藏密码' : '显示密码'" :aria-pressed="showPassword" :disabled="submitting" @click="showPassword = !showPassword">
            <svg v-if="showPassword" viewBox="0 0 24 24" fill="none" aria-hidden="true"><path d="m3 3 18 18M10.6 10.7a2 2 0 0 0 2.7 2.7M9.9 5.1A10.5 10.5 0 0 1 12 5c5.5 0 9.3 5.1 10 7-0.3.8-1.1 2.1-2.3 3.4M6.1 6.2C4.1 7.5 2.7 9.7 2 12c.8 2 4.5 7 10 7 1.3 0 2.5-.3 3.6-.8" stroke="currentColor" stroke-width="1.8" stroke-linecap="round"/></svg>
            <svg v-else viewBox="0 0 24 24" fill="none" aria-hidden="true"><path d="M2 12s3.5-7 10-7 10 7 10 7-3.5 7-10 7S2 12 2 12Z" stroke="currentColor" stroke-width="1.8"/><circle cx="12" cy="12" r="3" stroke="currentColor" stroke-width="1.8"/></svg>
          </button>
        </div>

        <label v-if="mode === 'register'" for="login-confirm">确认密码</label>
        <div v-if="mode === 'register'" class="password-field">
          <input id="login-confirm" ref="confirmInput" v-model="confirmPassword" :type="showPassword ? 'text' : 'password'" autocomplete="new-password" maxlength="128" :disabled="submitting" required placeholder="请再次输入密码" />
          <button type="button" class="password-toggle" :aria-label="showPassword ? '隐藏密码' : '显示密码'" :aria-pressed="showPassword" :disabled="submitting" @click="showPassword = !showPassword">
            <svg v-if="showPassword" viewBox="0 0 24 24" fill="none" aria-hidden="true"><path d="m3 3 18 18M10.6 10.7a2 2 0 0 0 2.7 2.7M9.9 5.1A10.5 10.5 0 0 1 12 5c5.5 0 9.3 5.1 10 7-0.3.8-1.1 2.1-2.3 3.4M6.1 6.2C4.1 7.5 2.7 9.7 2 12c.8 2 4.5 7 10 7 1.3 0 2.5-.3 3.6-.8" stroke="currentColor" stroke-width="1.8" stroke-linecap="round"/></svg>
            <svg v-else viewBox="0 0 24 24" fill="none" aria-hidden="true"><path d="M2 12s3.5-7 10-7 10 7 10 7-3.5 7-10 7S2 12 2 12Z" stroke="currentColor" stroke-width="1.8"/><circle cx="12" cy="12" r="3" stroke="currentColor" stroke-width="1.8"/></svg>
          </button>
        </div>

        <p v-if="error" class="login-error" role="alert" aria-live="assertive">{{ error }}</p>
        <p v-if="success" class="login-success" role="status" aria-live="polite">{{ success }}</p>
        <button class="login-submit" type="submit" :disabled="submitting">
          <span v-if="submitting" class="login-spinner" aria-hidden="true"></span>{{ submitting ? (mode === 'register' ? '正在注册…' : '正在验证…') : (mode === 'register' ? '注册账号' : '安全登录') }}
        </button>
      </form>

      <p v-if="demoAuthEnabled" class="login-note">当前为本地演示模式：仅用于未部署认证后端时的界面联调，不代表真实权限。</p>
      <p v-else class="login-note">本入口仅供授权救援人员使用。会话将在关闭浏览器标签页后失效。</p>
      <p class="login-switch">
        <template v-if="mode === 'login'">还没有账号？<button type="button" class="link-btn" @click="switchMode('register')">注册账号</button></template>
        <template v-else>已有账号？<button type="button" class="link-btn" @click="switchMode('login')">去登录</button></template>
      </p>
    </section>
  </main>
</template>

<style scoped>
.login-page {
  --cyan: #22d3ee;
  --cyan-dim: rgba(34, 211, 238, 0.7);
  --blue: #3b82f6;
  --ink: #0f172a;
  --muted: #94a3b8;
  min-height: 100dvh;
  display: grid;
  grid-template-columns: minmax(0, 1.25fr) minmax(380px, 440px);
  align-items: center;
  gap: clamp(40px, 7vw, 120px);
  padding: clamp(40px, 5vw, 90px);
  position: relative;
  isolation: isolate;
  overflow: hidden;
  background:
    radial-gradient(circle at 0% 0%, rgba(34, 211, 238, 0.14), transparent 32%),
    radial-gradient(circle at 100% 100%, rgba(59, 130, 246, 0.14), transparent 32%),
    linear-gradient(150deg, #020617 0%, #081426 45%, #0d1d36 100%);
  color: #e2e8f0;
}

.particle-canvas {
  position: absolute;
  inset: 0;
  width: 100%;
  height: 100%;
  z-index: -4;
  pointer-events: auto;
}

.login-gradient-overlay {
  position: absolute;
  inset: 0;
  z-index: -3;
  background:
    radial-gradient(circle at 20% 30%, rgba(34, 211, 238, 0.09) 0%, transparent 42%),
    radial-gradient(circle at 80% 70%, rgba(59, 130, 246, 0.09) 0%, transparent 42%),
    linear-gradient(135deg, rgba(2, 6, 23, 0.75) 0%, rgba(10, 25, 47, 0.45) 100%),
    var(--login-background);
  background-position: center;
  background-size: cover;
  filter: saturate(1.15) contrast(1.08);
  opacity: 0.92;
}

.tech-grid {
  position: absolute;
  inset: 0;
  z-index: -2;
  background-image:
    linear-gradient(rgba(125, 211, 252, 0.04) 1px, transparent 1px),
    linear-gradient(90deg, rgba(125, 211, 252, 0.04) 1px, transparent 1px);
  background-size: 56px 56px;
  mask-image: radial-gradient(ellipse at 30% 50%, black 0%, transparent 70%);
  animation: grid-drift 60s linear infinite;
}

@keyframes grid-drift {
  0% { background-position: 0 0; }
  100% { background-position: 56px 56px; }
}

.tech-crosshair {
  position: absolute;
  left: 18%;
  top: 28%;
  width: 220px;
  height: 220px;
  z-index: -2;
  pointer-events: none;
}

.crosshair-ring {
  position: absolute;
  inset: 0;
  border: 1px solid rgba(125, 211, 252, 0.12);
  border-radius: 50%;
  animation: ring-pulse 6s ease-out infinite;
}

.crosshair-ring:nth-child(2) {
  inset: 20%;
  animation-delay: 1s;
  border-color: rgba(59, 130, 246, 0.14);
}

.crosshair-ring:nth-child(3) {
  inset: 40%;
  animation-delay: 2s;
  border-color: rgba(34, 211, 238, 0.16);
}

@keyframes ring-pulse {
  0%, 100% { transform: scale(1); opacity: 0.35; }
  50% { transform: scale(1.06); opacity: 0.65; }
}

.orb {
  position: absolute;
  border-radius: 50%;
  filter: blur(90px);
  z-index: -3;
  opacity: 0.55;
  animation: float 18s ease-in-out infinite;
  pointer-events: none;
}

.orb-1 {
  width: 420px;
  height: 420px;
  background: rgba(34, 211, 238, 0.18);
  top: 5%;
  left: 6%;
}

.orb-2 {
  width: 340px;
  height: 340px;
  background: rgba(59, 130, 246, 0.16);
  bottom: 12%;
  left: 32%;
  animation-delay: -6s;
}

.orb-3 {
  width: 260px;
  height: 260px;
  background: rgba(14, 165, 233, 0.14);
  top: 45%;
  right: 34%;
  animation-delay: -12s;
}

@keyframes float {
  0%, 100% { transform: translate(0, 0); }
  33% { transform: translate(18px, -22px); }
  66% { transform: translate(-12px, 16px); }
}

.login-intro {
  max-width: 680px;
  z-index: 1;
  animation: intro-enter 0.9s cubic-bezier(0.16, 1, 0.3, 1) both;
}

@keyframes intro-enter {
  from { opacity: 0; transform: translateY(32px); }
  to { opacity: 1; transform: translateY(0); }
}

.login-brand {
  display: flex;
  align-items: center;
  gap: 24px;
  margin-bottom: 42px;
}

.login-brand-mark {
  width: 80px;
  height: 80px;
  display: grid;
  place-items: center;
  border-radius: 22px;
  background: linear-gradient(145deg, rgba(34, 211, 238, 0.2), rgba(59, 130, 246, 0.14));
  border: 1px solid rgba(125, 211, 252, 0.5);
  color: #7dd3fc;
  box-shadow:
    0 0 40px rgba(34, 211, 238, 0.28),
    inset 0 1px 0 rgba(255, 255, 255, 0.18);
  flex-shrink: 0;
  animation: brand-pulse 4s ease-in-out infinite;
}

@keyframes brand-pulse {
  0%, 100% { box-shadow: 0 0 40px rgba(34, 211, 238, 0.28), inset 0 1px 0 rgba(255, 255, 255, 0.18); }
  50% { box-shadow: 0 0 60px rgba(34, 211, 238, 0.42), inset 0 1px 0 rgba(255, 255, 255, 0.25); }
}

.login-brand-mark svg {
  width: 44px;
  height: 44px;
  filter: drop-shadow(0 0 8px rgba(125, 211, 252, 0.65));
}

.login-brand-text {
  display: flex;
  flex-direction: column;
  gap: 4px;
}

.login-eyebrow {
  color: #7dd3fc;
  font: 600 12px/1.3 ui-monospace, "Cascadia Mono", monospace;
  letter-spacing: 0.24em;
  text-shadow: 0 0 12px rgba(125, 211, 252, 0.45);
}

.login-intro h1 {
  margin: 0;
  font-size: clamp(50px, 6vw, 82px);
  font-weight: 850;
  letter-spacing: 0.02em;
  line-height: 1.02;
  color: #ffffff;
  text-shadow:
    0 0 40px rgba(125, 211, 252, 0.32),
    0 0 80px rgba(34, 211, 238, 0.18),
    0 3px 12px rgba(0, 0, 0, 0.35);
}

.login-tagline {
  margin: 0;
  font-size: clamp(22px, 2.4vw, 32px);
  font-weight: 500;
  color: #bae6fd;
  letter-spacing: 0.08em;
  text-shadow: 0 0 16px rgba(186, 230, 253, 0.25);
}

.hero-statement {
  margin-bottom: 28px;
}

.hero-statement h2 {
  margin: 0 0 18px;
  font-size: clamp(28px, 3.2vw, 46px);
  font-weight: 750;
  line-height: 1.15;
  display: flex;
  align-items: center;
  flex-wrap: wrap;
  gap: 12px 16px;
}

.text-glow {
  background: linear-gradient(90deg, #ffffff 0%, #7dd3fc 55%, #38bdf8 100%);
  -webkit-background-clip: text;
  -webkit-text-fill-color: transparent;
  background-clip: text;
  text-shadow: none;
  filter: drop-shadow(0 0 18px rgba(125, 211, 252, 0.25));
}

.divider {
  color: rgba(125, 211, 252, 0.45);
  font-weight: 300;
  user-select: none;
}

.login-description {
  max-width: 520px;
  margin: 0;
  color: #cbd5e1;
  font-size: 17px;
  line-height: 1.85;
}

.login-status {
  display: inline-flex;
  align-items: center;
  gap: 10px;
  padding: 10px 16px;
  border: 1px solid rgba(125, 211, 252, 0.32);
  border-radius: 999px;
  background: rgba(15, 23, 42, 0.55);
  color: #7dd3fc;
  font-size: 13px;
  font-weight: 600;
  backdrop-filter: blur(12px);
}

.login-status span {
  width: 10px;
  height: 10px;
  border-radius: 50%;
  background: #22d3ee;
  box-shadow: 0 0 0 4px rgba(34, 211, 238, 0.22), 0 0 12px rgba(34, 211, 238, 0.7);
  animation: status-blink 2s ease-in-out infinite;
}

@keyframes status-blink {
  0%, 100% { opacity: 1; }
  50% { opacity: 0.45; }
}

.feature-grid {
  display: grid;
  grid-template-columns: repeat(3, 1fr);
  gap: 14px;
  margin: 36px 0 28px;
}

.feature-card {
  display: flex;
  align-items: flex-start;
  gap: 14px;
  padding: 18px 16px;
  border-radius: 18px;
  background: rgba(15, 23, 42, 0.55);
  border: 1px solid rgba(125, 211, 252, 0.18);
  box-shadow: 0 8px 24px rgba(0, 0, 0, 0.2);
  backdrop-filter: blur(14px);
  transition: transform 0.2s ease, border-color 0.2s ease, box-shadow 0.2s ease;
}

.feature-card:hover {
  transform: translateY(-3px);
  border-color: rgba(125, 211, 252, 0.35);
  box-shadow: 0 14px 34px rgba(0, 0, 0, 0.28), 0 0 24px rgba(34, 211, 238, 0.1);
}

.feature-icon {
  width: 40px;
  height: 40px;
  display: grid;
  place-items: center;
  border-radius: 12px;
  background: rgba(34, 211, 238, 0.12);
  color: #7dd3fc;
  flex-shrink: 0;
}

.feature-icon svg {
  width: 22px;
  height: 22px;
}

.feature-card h3 {
  margin: 0 0 4px;
  font-size: 15px;
  font-weight: 700;
  color: #e2e8f0;
}

.feature-card p {
  margin: 0;
  font-size: 12px;
  color: #94a3b8;
  line-height: 1.5;
}

.stats-row {
  display: flex;
  gap: 32px;
  margin-top: 8px;
}

.stat {
  display: flex;
  flex-direction: column;
  gap: 4px;
}

.stat-value {
  font-size: 24px;
  font-weight: 800;
  color: #ffffff;
  text-shadow: 0 0 18px rgba(125, 211, 252, 0.35);
  font-variant-numeric: tabular-nums;
}

.stat-label {
  font-size: 12px;
  color: #94a3b8;
  letter-spacing: 0.04em;
}

.login-card {
  width: 100%;
  padding: clamp(34px, 3.6vw, 46px);
  border: 1px solid rgba(125, 211, 252, 0.28);
  border-radius: 28px;
  background: rgba(15, 23, 42, 0.72);
  box-shadow:
    0 40px 100px rgba(0, 0, 0, 0.42),
    0 0 0 1px rgba(255, 255, 255, 0.05) inset,
    0 0 70px rgba(34, 211, 238, 0.1);
  backdrop-filter: blur(26px);
  z-index: 1;
  animation: card-enter 0.85s 0.12s cubic-bezier(0.16, 1, 0.3, 1) both;
}

@keyframes card-enter {
  from { opacity: 0; transform: translateY(26px) scale(0.98); }
  to { opacity: 1; transform: translateY(0) scale(1); }
}

.login-card-head {
  margin-bottom: 28px;
}

.login-card-eyebrow {
  margin: 0 0 10px;
  color: #7dd3fc;
  font: 600 11px/1.3 ui-monospace, "Cascadia Mono", monospace;
  letter-spacing: 0.18em;
}

.login-card-head h2 {
  margin: 0 0 10px;
  color: #ffffff;
  font-size: 28px;
  font-weight: 700;
  line-height: 1.25;
}

.login-card-head span {
  display: block;
  color: #94a3b8;
  font-size: 14px;
  line-height: 1.6;
}

.login-form {
  display: grid;
  gap: 10px;
  margin-top: 30px;
}

.login-form label {
  color: #bae6fd;
  font-size: 14px;
  font-weight: 600;
  margin-bottom: 2px;
}

.login-form input {
  width: 100%;
  min-height: 54px;
  padding: 12px 16px;
  border: 1px solid rgba(125, 211, 252, 0.22);
  border-radius: 14px;
  background: rgba(2, 6, 23, 0.5);
  color: #f1f5f9;
  font: inherit;
  outline: none;
  transition: border-color 0.2s ease, box-shadow 0.2s ease, background 0.2s ease;
}

.login-form input::placeholder {
  color: #64748b;
}

.login-form input:focus {
  border-color: rgba(34, 211, 238, 0.7);
  background: rgba(2, 6, 23, 0.6);
  box-shadow: 0 0 0 4px rgba(34, 211, 238, 0.13), 0 0 22px rgba(34, 211, 238, 0.1);
}

.login-form input:disabled {
  opacity: 0.55;
}

.password-field {
  position: relative;
  margin-bottom: 4px;
}

.password-field input {
  padding-right: 54px;
}

.password-toggle {
  position: absolute;
  top: 5px;
  right: 5px;
  width: 44px;
  height: 44px;
  display: grid;
  place-items: center;
  border: 0;
  border-radius: 10px;
  background: transparent;
  color: #7dd3fc;
  cursor: pointer;
  transition: background 0.18s ease, color 0.18s ease;
}

.password-toggle:hover {
  background: rgba(34, 211, 238, 0.12);
  color: #22d3ee;
}

.password-toggle svg {
  width: 20px;
  height: 20px;
}

.login-error {
  margin: 2px 0;
  padding: 11px 13px;
  border-radius: 11px;
  background: rgba(220, 38, 38, 0.12);
  border: 1px solid rgba(248, 113, 113, 0.25);
  color: #fca5a5;
  font-size: 13px;
  line-height: 1.5;
}

.login-success {
  margin: 2px 0;
  padding: 11px 13px;
  border-radius: 11px;
  background: rgba(22, 163, 74, 0.12);
  border: 1px solid rgba(74, 222, 128, 0.25);
  color: #86efac;
  font-size: 13px;
  line-height: 1.5;
}

.login-submit {
  min-height: 54px;
  margin-top: 10px;
  display: flex;
  align-items: center;
  justify-content: center;
  gap: 10px;
  border: 0;
  border-radius: 14px;
  background: linear-gradient(100deg, #0ea5e9 0%, #22d3ee 100%);
  color: #020617;
  font: 700 15px/1 inherit;
  cursor: pointer;
  box-shadow: 0 12px 32px rgba(14, 165, 233, 0.34), 0 0 24px rgba(34, 211, 238, 0.18);
  transition: transform 0.15s ease, box-shadow 0.2s ease, filter 0.2s ease;
}

.login-submit:hover:not(:disabled) {
  transform: translateY(-2px);
  box-shadow: 0 16px 40px rgba(14, 165, 233, 0.42), 0 0 34px rgba(34, 211, 238, 0.26);
  filter: brightness(1.08);
}

.login-submit:disabled {
  opacity: 0.65;
  cursor: not-allowed;
}

.login-spinner {
  width: 18px;
  height: 18px;
  border: 2.5px solid rgba(2, 6, 23, 0.2);
  border-top-color: #020617;
  border-radius: 50%;
  animation: spin 0.8s linear infinite;
}

@keyframes spin {
  to { transform: rotate(360deg); }
}

.login-note {
  margin: 18px 0 0;
  color: #64748b;
  font-size: 12px;
  line-height: 1.6;
}

.login-switch {
  margin-top: 18px;
  text-align: center;
  color: #94a3b8;
  font-size: 13px;
}

.login-switch .link-btn {
  border: 0;
  background: transparent;
  color: #22d3ee;
  font: inherit;
  font-weight: 650;
  cursor: pointer;
  padding: 2px 5px;
  border-radius: 6px;
  transition: background 0.15s ease, color 0.15s ease;
}

.login-switch .link-btn:hover {
  background: rgba(34, 211, 238, 0.1);
  color: #67e8f9;
  text-decoration: underline;
}

@media (max-width: 980px) {
  .login-page {
    grid-template-columns: 1fr;
    align-content: start;
    gap: 40px;
    padding: 32px 22px;
  }
  .login-intro {
    padding-top: 8px;
    max-width: 560px;
    justify-self: center;
    text-align: center;
  }
  .login-brand {
    justify-content: center;
  }
  .hero-statement h2 {
    justify-content: center;
  }
  .login-description {
    margin: 0 auto;
  }
  .feature-grid {
    grid-template-columns: repeat(3, 1fr);
    max-width: 560px;
    margin: 32px auto 24px;
  }
  .stats-row {
    justify-content: center;
  }
  .login-card {
    max-width: 480px;
    justify-self: center;
    padding: 30px 24px;
    border-radius: 22px;
  }
  .tech-crosshair {
    left: 50%;
    top: 12%;
    transform: translateX(-50%);
  }
}

@media (max-width: 520px) {
  .feature-grid {
    grid-template-columns: 1fr;
  }
  .feature-card {
    flex-direction: row;
    align-items: center;
  }
  .stats-row {
    gap: 24px;
  }
  .stat-value {
    font-size: 20px;
  }
  .login-intro h1 {
    font-size: 42px;
  }
}

@media (prefers-reduced-motion: reduce) {
  .login-intro,
  .login-card,
  .login-spinner,
  .tech-grid,
  .tech-crosshair,
  .orb,
  .crosshair-ring {
    animation: none;
  }
  .login-brand-mark,
  .login-status span {
    animation: none;
  }
  .login-form input,
  .password-toggle,
  .login-submit,
  .link-btn,
  .feature-card {
    transition: none;
  }
  .feature-card:hover {
    transform: none;
  }
}
</style>
