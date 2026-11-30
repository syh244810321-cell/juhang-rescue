<script setup>
import { computed, onMounted, ref } from 'vue'
import { getSessionToken, useAuth } from '../composables/useAuth.js'
import { demoAuditLogs, demoManagedAccounts } from '../composables/demoData.js'
import { personnelIcon } from '../assets/icons/rescue/index.js'

const apiBase = import.meta.env.VITE_API_BASE || `${window.location.origin}/api`
const demoMode = import.meta.env.VITE_DEMO_AUTH === 'true'
  && typeof window !== 'undefined'
  && new URLSearchParams(window.location.search).get('demo') === '1'
const { username } = useAuth()

const ROLE_META = {
  ADMIN: {
    label: '管理员', short: '管', tone: 'admin',
    description: '负责账号、角色和全局配置，拥有完整指挥台访问权限。',
    capabilities: ['账号新增、停用和删除', '角色分配与密码重置', '设备、事件、任务和地图全量操作'],
  },
  COMMANDER: {
    label: '指挥员', short: '指', tone: 'commander',
    description: '负责现场态势研判、任务下发和事件处置，不管理账号。',
    capabilities: ['查看态势与 GIS 地图', '下发搜救任务和现场指令', '确认、处置和关闭事件'],
  },
  FIELD: {
    label: '现场队员', short: '队', tone: 'field',
    description: '面向现场执行人员，重点查看个人设备、任务和通讯信息。',
    capabilities: ['查看分配的设备和任务', '接收通讯指令与会议邀请', '回传现场状态和影像'],
  },
}

const AUDIT_ACTION_LABEL = {
  ACCOUNT_CREATED: '创建账号', ACCOUNT_UPDATED: '更新账号', ACCOUNT_DELETED: '删除账号',
  ACCOUNT_PASSWORD_RESET: '重置密码', ACCOUNT_PASSWORD_CHANGED: '修改密码', ACCOUNT_REGISTERED: '账号注册',
  EVENT_CREATED: '创建事件', EVENT_STATUS_CHANGED: '事件状态变更', EVENT_DELETED: '删除事件',
  EVIDENCE_REVIEWED: '复核证据', DISPATCH_CREATED: '创建调度', DISPATCH_STATUS_CHANGED: '更新调度',
  DISPATCH_RETRIED: '重试下发', ACCESS_DENIED: '越权拦截',
}
const AUDIT_TARGET_LABEL = { ACCOUNT: '账号', EVENT: '事件', EVIDENCE: '证据', DISPATCH: '调度', HTTP: '接口' }

const accounts = ref([])
const auditLogs = ref([])
const profile = ref(null)
const loading = ref(false)
const submitting = ref(false)
const error = ref('')
const message = ref('')
const query = ref('')
const roleFilter = ref('ALL')
const statusFilter = ref('ALL')
const selectedAccount = ref(null)
const selectedRole = ref('ADMIN')
const drawerOpen = ref(false)
const drawerMode = ref('create')
const form = ref(emptyForm())
const passwordTarget = ref(null)
const newPassword = ref('')
const confirmPassword = ref('')

function emptyForm() {
  return { id: null, username: '', displayName: '', password: '', role: 'FIELD', enabled: true }
}

function roleMeta(role) { return ROLE_META[role] || ROLE_META.FIELD }
function roleLabel(role) { return roleMeta(role).label }
function auditActionLabel(action) { return AUDIT_ACTION_LABEL[action] || action || '其他操作' }
function auditTargetLabel(type) { return AUDIT_TARGET_LABEL[type] || type || '对象' }
function accountInitial(account) { return (account?.displayName || account?.username || '?').slice(0, 1).toUpperCase() }
function formatDate(value) {
  if (!value) return '从未登录'
  const date = new Date(value)
  return Number.isNaN(date.getTime()) ? '—' : date.toLocaleString('zh-CN', { month: '2-digit', day: '2-digit', hour: '2-digit', minute: '2-digit' })
}
function formatCreated(value) {
  if (!value) return '—'
  const date = new Date(value)
  return Number.isNaN(date.getTime()) ? '—' : date.toLocaleDateString('zh-CN', { year: 'numeric', month: '2-digit', day: '2-digit' })
}

async function api(path, options = {}) {
  const headers = new Headers(options.headers || {})
  const token = getSessionToken()
  if (token) headers.set('Authorization', `Bearer ${token}`)
  const response = await fetch(`${apiBase}${path}`, { ...options, headers })
  if (!response.ok) {
    let detail = `请求失败（${response.status}）`
    try { detail = (await response.json())?.message || detail } catch {}
    throw new Error(detail)
  }
  if (response.status === 204) return null
  return response.json()
}

async function load() {
  loading.value = true
  error.value = ''
  if (demoMode) {
    profile.value = { ...demoManagedAccounts[0] }
    accounts.value = demoManagedAccounts.map(item => ({ ...item }))
    auditLogs.value = demoAuditLogs.map(item => ({ ...item }))
    selectedAccount.value = accounts.value[0] || null
    loading.value = false
    return
  }
  try {
    profile.value = await api('/auth/me')
    try {
      accounts.value = await api('/auth/admin/accounts')
      if (!selectedAccount.value && accounts.value.length) selectedAccount.value = accounts.value[0]
      if (selectedAccount.value) {
        selectedAccount.value = accounts.value.find(item => item.id === selectedAccount.value.id) || accounts.value[0] || null
      }
      try { auditLogs.value = await api('/audit') } catch { auditLogs.value = [] }
    } catch (accountError) {
      accounts.value = []
      error.value = accountError.message || '当前账号没有账号管理权限'
    }
  } catch (loadError) {
    error.value = loadError.message || '账号信息加载失败，请确认登录会话仍有效。'
  } finally {
    loading.value = false
  }
}

const filteredAccounts = computed(() => {
  const keyword = query.value.trim().toLowerCase()
  return accounts.value.filter(account => {
    const matchesQuery = !keyword || [account.username, account.displayName, roleLabel(account.role)].some(value => String(value || '').toLowerCase().includes(keyword))
    const matchesRole = roleFilter.value === 'ALL' || account.role === roleFilter.value
    const matchesStatus = statusFilter.value === 'ALL' || (statusFilter.value === 'ENABLED' ? account.enabled : !account.enabled)
    return matchesQuery && matchesRole && matchesStatus
  })
})
const enabledCount = computed(() => accounts.value.filter(item => item.enabled).length)
const disabledCount = computed(() => accounts.value.filter(item => !item.enabled).length)
const editableCount = computed(() => accounts.value.filter(item => item.editable).length)
const roleCount = computed(() => new Set(accounts.value.map(item => item.role)).size)
const selectedRoleMeta = computed(() => roleMeta(selectedRole.value))
const selectedRoleMembers = computed(() => accounts.value.filter(item => item.role === selectedRole.value))
const currentRole = computed(() => profile.value?.role || 'FIELD')

function selectAccount(account) { selectedAccount.value = account }
function openCreate() {
  drawerMode.value = 'create'
  form.value = emptyForm()
  drawerOpen.value = true
  message.value = ''
}
function openEdit(account) {
  if (!account.editable) return
  drawerMode.value = 'edit'
  form.value = { id: account.id, username: account.username, displayName: account.displayName || '', password: '', role: account.role || 'FIELD', enabled: account.enabled }
  drawerOpen.value = true
  message.value = ''
}
function closeDrawer() { drawerOpen.value = false }

async function saveAccount() {
  if (!form.value.username.trim()) { message.value = '请填写账号名'; return }
  if (drawerMode.value === 'create' && form.value.password.length < 8) { message.value = '初始密码至少 8 位'; return }
  submitting.value = true
  message.value = ''
  if (demoMode) {
    if (drawerMode.value === 'create') {
      const created = { ...form.value, id: `demo-account-${Date.now()}`, displayName: form.value.displayName.trim(), username: form.value.username.trim(), enabled: true, editable: true, managedByEnvironment: false, lastLoginAt: null, createdAt: new Date().toISOString() }
      accounts.value = [created, ...accounts.value]
      selectedAccount.value = created
      message.value = '演示账号已创建（仅保存在当前页面）'
    } else {
      const index = accounts.value.findIndex(item => item.id === form.value.id)
      const updated = { ...accounts.value[index], displayName: form.value.displayName.trim(), role: form.value.role, enabled: form.value.enabled }
      if (index >= 0) accounts.value.splice(index, 1, updated)
      selectedAccount.value = updated
      message.value = '演示账号信息已更新'
    }
    drawerOpen.value = false
    submitting.value = false
    return
  }
  try {
    if (drawerMode.value === 'create') {
      const created = await api('/auth/admin/accounts', { method: 'POST', headers: { 'content-type': 'application/json' }, body: JSON.stringify({ username: form.value.username.trim(), password: form.value.password, displayName: form.value.displayName.trim(), role: form.value.role }) })
      message.value = '账号已创建'
      drawerOpen.value = false
      selectedAccount.value = created
    } else {
      const updated = await api(`/auth/admin/accounts/${form.value.id}`, { method: 'PATCH', headers: { 'content-type': 'application/json' }, body: JSON.stringify({ displayName: form.value.displayName.trim(), role: form.value.role, enabled: form.value.enabled }) })
      message.value = '账号信息已更新'
      drawerOpen.value = false
      selectedAccount.value = updated
    }
    await load()
  } catch (saveError) {
    message.value = saveError.message || '保存失败'
  } finally {
    submitting.value = false
  }
}

async function toggleAccount(account) {
  if (!account.editable) return
  if (demoMode) {
    account.enabled = !account.enabled
    selectedAccount.value = account
    message.value = account.enabled ? '演示账号已启用' : '演示账号已停用'
    return
  }
  try {
    const updated = await api(`/auth/admin/accounts/${account.id}`, { method: 'PATCH', headers: { 'content-type': 'application/json' }, body: JSON.stringify({ enabled: !account.enabled }) })
    selectedAccount.value = updated
    message.value = updated.enabled ? '账号已启用' : '账号已停用'
    await load()
  } catch (toggleError) { message.value = toggleError.message || '状态更新失败' }
}

function openReset(account) {
  if (!account.editable) return
  passwordTarget.value = account
  newPassword.value = ''
  confirmPassword.value = ''
  message.value = ''
}
function closeReset() { passwordTarget.value = null }
async function resetPassword() {
  if (newPassword.value.length < 8) { message.value = '新密码至少 8 位'; return }
  if (newPassword.value !== confirmPassword.value) { message.value = '两次输入的密码不一致'; return }
  submitting.value = true
  if (demoMode) {
    message.value = `已模拟重置 ${passwordTarget.value.username} 的密码（未写入真实账号）`
    closeReset()
    submitting.value = false
    return
  }
  try {
    await api(`/auth/admin/accounts/${passwordTarget.value.id}/reset-password`, { method: 'POST', headers: { 'content-type': 'application/json' }, body: JSON.stringify({ newPassword: newPassword.value }) })
    message.value = `已重置 ${passwordTarget.value.username} 的密码`
    closeReset()
    await load()
  } catch (resetError) { message.value = resetError.message || '密码重置失败' }
  finally { submitting.value = false }
}

async function removeAccount(account) {
  if (!account.editable || !window.confirm(`确认删除账号“${account.username}”？删除后无法恢复。`)) return
  if (demoMode) {
    accounts.value = accounts.value.filter(item => item.id !== account.id)
    selectedAccount.value = accounts.value[0] || null
    message.value = `演示账号 ${account.username} 已从当前页面移除`
    return
  }
  try {
    await api(`/auth/admin/accounts/${account.id}`, { method: 'DELETE' })
    message.value = `账号 ${account.username} 已删除`
    selectedAccount.value = null
    await load()
  } catch (deleteError) { message.value = deleteError.message || '删除失败' }
}

async function updateRole(account, role) {
  if (!account.editable || !role) return
  if (demoMode) {
    account.role = role
    selectedAccount.value = account
    message.value = '演示角色已更新'
    return
  }
  try {
    const updated = await api(`/auth/admin/accounts/${account.id}`, { method: 'PATCH', headers: { 'content-type': 'application/json' }, body: JSON.stringify({ role }) })
    selectedAccount.value = updated
    message.value = '角色已更新；该账号下次登录后生效'
    await load()
  } catch (roleError) { message.value = roleError.message || '角色更新失败' }
}

onMounted(load)
</script>

<template>
  <div class="view account-view">
    <header class="topbar account-topbar">
      <div class="account-title"><img :src="personnelIcon" alt=""><div><small>ACCESS &amp; IDENTITY</small><h2>账号管理</h2><p>统一维护指挥中心账号、角色和访问状态</p></div></div>
      <div class="account-top-actions"><span v-if="profile" class="account-current"><i></i>{{ profile.displayName || profile.username }} · {{ roleLabel(profile.role) }}</span><button class="account-primary" type="button" :disabled="!editableCount && currentRole !== 'ADMIN'" @click="openCreate">＋ 新增账号</button></div>
    </header>

    <main class="account-content">
      <div v-if="message" class="account-feedback" role="status">{{ message }}</div>
      <div v-if="error" class="account-feedback account-feedback--error" role="alert"><span>{{ error }}</span><button type="button" @click="load">重新加载</button></div>

      <section class="account-stat-pills" aria-label="账号统计">
        <article><span>账号总数</span><strong>{{ accounts.length }}</strong><small>含配置管理员</small></article>
        <article class="is-green"><span>已启用</span><strong>{{ enabledCount }}</strong><small>可登录指挥中心</small></article>
        <article class="is-muted"><span>已停用</span><strong>{{ disabledCount }}</strong><small>暂不允许登录</small></article>
        <article class="is-cyan"><span>已分配角色</span><strong>{{ roleCount }}</strong><small>管理员可维护</small></article>
      </section>

      <div class="account-layout">
        <section class="panel account-table-panel">
          <div class="account-section-head"><div><small class="account-eyebrow">ACCOUNT DIRECTORY</small><h3>账号目录</h3><p>账号状态直接影响登录和会议邀请；配置管理员由后端环境变量管理。</p></div><span class="account-count">{{ filteredAccounts.length }} / {{ accounts.length }}</span></div>
          <div class="account-filters">
            <label class="account-search"><span class="sr-only">搜索账号</span><input v-model="query" type="search" placeholder="搜索账号、显示名称或角色"><span>⌕</span></label>
            <select v-model="roleFilter" aria-label="按角色筛选"><option value="ALL">全部角色</option><option v-for="(_, key) in ROLE_META" :key="key" :value="key">{{ roleLabel(key) }}</option></select>
            <select v-model="statusFilter" aria-label="按状态筛选"><option value="ALL">全部状态</option><option value="ENABLED">已启用</option><option value="DISABLED">已停用</option></select>
          </div>
          <div class="account-table-wrap">
            <table class="account-table">
              <thead><tr><th>账号</th><th>角色</th><th>状态</th><th>最后登录</th><th>创建时间</th><th>操作</th></tr></thead>
              <tbody>
                <tr v-if="loading"><td colspan="6" class="account-empty-row">正在读取账号目录…</td></tr>
                <tr v-else-if="!filteredAccounts.length"><td colspan="6" class="account-empty-row">暂无匹配账号</td></tr>
                <template v-else>
                  <tr v-for="account in filteredAccounts" :key="account.id || account.username" :class="{ 'is-selected': selectedAccount?.id === account.id && selectedAccount?.username === account.username }" @click="selectAccount(account)">
                    <td><div class="account-person"><span class="account-avatar" :class="`account-avatar--${roleMeta(account.role).tone}`">{{ accountInitial(account) }}</span><span><b>{{ account.displayName || account.username }}</b><small>{{ account.username }}<em v-if="!account.editable">配置管理员</em></small></span></div></td>
                    <td><select v-if="account.editable" class="account-role-select" :value="account.role" aria-label="修改账号角色" @click.stop @change="updateRole(account, $event.target.value)"><option v-for="(_, key) in ROLE_META" :key="key" :value="key">{{ roleLabel(key) }}</option></select><span v-else class="role-tag" :class="`role-tag--${roleMeta(account.role).tone}`">{{ roleLabel(account.role) }}</span></td>
                    <td><span class="account-status" :class="account.enabled ? 'is-on' : 'is-off'"><i></i>{{ account.enabled ? '已启用' : '已停用' }}</span></td>
                    <td><span class="account-time">{{ formatDate(account.lastLoginAt) }}</span></td>
                    <td><span class="account-time">{{ formatCreated(account.createdAt) }}</span></td>
                    <td><div v-if="account.editable" class="account-row-actions"><button type="button" @click.stop="openEdit(account)">编辑</button><button type="button" @click.stop="toggleAccount(account)">{{ account.enabled ? '停用' : '启用' }}</button><button type="button" @click.stop="openReset(account)">重置密码</button><button class="is-danger" type="button" @click.stop="removeAccount(account)">删除</button></div><span v-else class="account-managed">环境管理</span></td>
                  </tr>
                </template>
              </tbody>
            </table>
          </div>
        </section>

        <aside class="account-side">
          <section class="panel account-profile-card">
            <div class="account-section-head account-section-head--compact"><div><small class="account-eyebrow">SELECTED ACCOUNT</small><h3>账号详情</h3></div><span v-if="selectedAccount" class="account-live-dot" :class="{ 'is-disabled': !selectedAccount.enabled }">{{ selectedAccount.enabled ? '已启用' : '已停用' }}</span></div>
            <div v-if="selectedAccount" class="account-profile-main"><span class="account-avatar account-avatar--large" :class="`account-avatar--${roleMeta(selectedAccount.role).tone}`">{{ accountInitial(selectedAccount) }}</span><div><strong>{{ selectedAccount.displayName || selectedAccount.username }}</strong><span>{{ selectedAccount.username }}</span><b class="role-tag" :class="`role-tag--${roleMeta(selectedAccount.role).tone}`">{{ roleLabel(selectedAccount.role) }}</b></div></div>
            <div v-if="selectedAccount" class="account-detail-grid"><div><span>最后登录</span><b>{{ formatDate(selectedAccount.lastLoginAt) }}</b></div><div><span>创建时间</span><b>{{ formatCreated(selectedAccount.createdAt) }}</b></div><div><span>账号来源</span><b>{{ selectedAccount.managedByEnvironment ? '环境配置' : '后台创建' }}</b></div><div><span>访问状态</span><b :class="selectedAccount.enabled ? 'is-enabled' : 'is-disabled'">{{ selectedAccount.enabled ? '允许登录' : '禁止登录' }}</b></div></div>
            <p v-if="selectedAccount?.managedByEnvironment" class="account-note">配置管理员由后端环境变量维护，网页端不暴露密码，也不允许删除或修改。</p>
            <p v-else-if="selectedAccount" class="account-note">账号角色同时影响指挥台操作、任务可见范围和会议邀请权限。</p>
            <div v-if="selectedAccount?.editable" class="account-detail-actions"><button type="button" @click="openEdit(selectedAccount)">编辑资料</button><button type="button" @click="openReset(selectedAccount)">重置密码</button><button type="button" @click="toggleAccount(selectedAccount)">{{ selectedAccount.enabled ? '停用账号' : '启用账号' }}</button></div>
            <p v-if="!selectedAccount" class="account-empty-detail">请从左侧选择一个账号查看详情</p>
            <div class="account-audit-strip">
              <div class="account-audit-head"><div><small class="account-eyebrow">AUDIT TRAIL</small><h4>最近操作</h4></div><span>只读 · {{ auditLogs.length }}</span></div>
              <div v-if="!auditLogs.length" class="account-audit-empty">暂无可显示的审计记录</div>
              <ul v-else class="account-audit-list">
                <li v-for="log in auditLogs.slice(0, 5)" :key="log.id || `${log.createdAt}-${log.action}`">
                  <span class="account-audit-status" :class="log.result === 'DENIED' ? 'is-denied' : 'is-success'"></span>
                  <div><strong>{{ auditActionLabel(log.action) }}</strong><span>{{ log.actor }} · {{ auditTargetLabel(log.targetType) }} {{ log.targetId || '' }}</span></div>
                  <time>{{ formatDate(log.createdAt) }}</time>
                </li>
              </ul>
            </div>
          </section>

          <section class="panel role-policy-card">
            <div class="account-section-head account-section-head--compact"><div><small class="account-eyebrow">ROLE POLICY</small><h3>角色与权限范围</h3></div><span>{{ selectedRoleMembers.length }} 个账号</span></div>
            <div class="role-policy-body">
              <div class="role-switcher" role="tablist" aria-label="选择角色">
                <button v-for="(_, key) in ROLE_META" :key="key" type="button" :class="{ active: selectedRole === key }" :aria-pressed="selectedRole === key" @click="selectedRole = key"><span class="role-mini-avatar" :class="`account-avatar--${roleMeta(key).tone}`">{{ roleMeta(key).short }}</span><span>{{ roleLabel(key) }}</span><b>{{ accounts.filter(item => item.role === key).length }}</b></button>
              </div>
              <div class="role-policy-detail"><div class="role-policy-title"><span class="role-mini-avatar" :class="`account-avatar--${selectedRoleMeta.tone}`">{{ selectedRoleMeta.short }}</span><div><strong>{{ selectedRoleMeta.label }}</strong><p>{{ selectedRoleMeta.description }}</p></div></div><ul><li v-for="item in selectedRoleMeta.capabilities" :key="item"><i>✓</i>{{ item }}</li></ul></div>
              <div class="role-member-panel"><div><b>该角色账号</b><span>{{ selectedRoleMembers.length }} 个</span></div><ul><li v-for="account in selectedRoleMembers" :key="account.id || account.username" @click="selectAccount(account)"><span class="role-mini-avatar" :class="`account-avatar--${roleMeta(account.role).tone}`">{{ accountInitial(account) }}</span><span><b>{{ account.displayName || account.username }}</b><small>{{ account.username }}</small></span><i :class="account.enabled ? 'is-on' : 'is-off'"></i></li></ul><p v-if="!selectedRoleMembers.length">暂无该角色账号</p></div>
            </div>
          </section>
        </aside>
      </div>
      <p class="account-footnote">当前版本采用管理员 / 指挥员 / 现场队员三级角色，权限在后端统一校验；角色切换后建议重新登录。表格支持横向滚动，避免大屏与窄屏下操作列挤压内容。</p>
    </main>

    <div v-if="drawerOpen" class="account-modal-mask" role="presentation" @click.self="closeDrawer">
      <section class="account-modal" role="dialog" aria-modal="true" :aria-label="drawerMode === 'create' ? '新增账号' : '编辑账号'"><button class="account-modal-close" type="button" aria-label="关闭" @click="closeDrawer">×</button><small class="account-eyebrow">{{ drawerMode === 'create' ? 'NEW ACCOUNT' : 'EDIT ACCOUNT' }}</small><h3>{{ drawerMode === 'create' ? '新增账号' : '编辑账号' }}</h3><p>{{ drawerMode === 'create' ? '创建后可立即用于网页登录和会议邀请。' : '调整显示名称、角色和启用状态。' }}</p>
        <div class="account-form"><label>账号名<input v-model="form.username" :disabled="drawerMode === 'edit'" type="text" maxlength="64" placeholder="如 field-01"></label><label>显示名称<input v-model="form.displayName" type="text" maxlength="80" placeholder="如 北侧小组"></label><label v-if="drawerMode === 'create'">初始密码<input v-model="form.password" type="password" minlength="8" placeholder="至少 8 位"></label><label>角色<select v-model="form.role"><option v-for="(_, key) in ROLE_META" :key="key" :value="key">{{ roleLabel(key) }}</option></select></label><label v-if="drawerMode === 'edit'" class="account-check"><input v-model="form.enabled" type="checkbox"><span>允许该账号登录</span></label></div>
        <div class="account-modal-actions"><button type="button" class="account-secondary" @click="closeDrawer">取消</button><button type="button" class="account-primary" :disabled="submitting" @click="saveAccount">{{ submitting ? '保存中…' : '保存账号' }}</button></div>
      </section>
    </div>

    <div v-if="passwordTarget" class="account-modal-mask" role="presentation" @click.self="closeReset"><section class="account-modal account-modal--small" role="dialog" aria-modal="true" aria-label="重置密码"><button class="account-modal-close" type="button" aria-label="关闭" @click="closeReset">×</button><small class="account-eyebrow">RESET PASSWORD</small><h3>重置密码</h3><p>正在为“{{ passwordTarget.username }}”设置新的登录密码。</p><div class="account-form"><label>新密码<input v-model="newPassword" type="password" minlength="8" placeholder="至少 8 位"></label><label>确认新密码<input v-model="confirmPassword" type="password" minlength="8" placeholder="再次输入新密码"></label></div><div class="account-modal-actions"><button type="button" class="account-secondary" @click="closeReset">取消</button><button type="button" class="account-primary" :disabled="submitting" @click="resetPassword">{{ submitting ? '提交中…' : '确认重置' }}</button></div></section></div>
  </div>
</template>

<style scoped>
.account-view{background:linear-gradient(180deg,#f4faff 0%,#eef6fd 100%);color:#254b70}.account-topbar{min-height:76px;padding:13px 24px;background:rgba(255,255,255,.88);border-bottom:1px solid #dceaf7;box-shadow:0 6px 18px rgba(63,111,158,.06)}.account-title{display:flex;align-items:center;gap:11px;min-width:0}.account-title>img{width:34px;height:34px;padding:7px;border:1px solid #cfe2fb;border-radius:10px;background:#edf5ff}.account-title small,.account-eyebrow{display:block;color:#7999b9;font:700 9px/1.2 ui-monospace,"Cascadia Mono",monospace;letter-spacing:.14em}.account-title h2{margin:4px 0 2px;color:#254c77;font-size:21px}.account-title p{margin:0;color:#819ab3;font-size:11px}.account-top-actions{display:flex;align-items:center;gap:12px}.account-current{display:flex;align-items:center;gap:6px;color:#6684a0;font-size:11px;white-space:nowrap}.account-current i,.account-live-dot:before{width:7px;height:7px;border-radius:50%;background:#31ba8a;box-shadow:0 0 0 4px rgba(49,186,138,.13);content:""}.account-primary,.account-secondary{border:0;border-radius:9px;padding:9px 14px;font:600 12px/1 "Microsoft YaHei",sans-serif;cursor:pointer}.account-primary{background:#3f82eb;color:#fff;box-shadow:0 6px 14px rgba(63,130,235,.2)}.account-primary:hover{background:#2f71da}.account-primary:disabled{opacity:.5;cursor:not-allowed}.account-secondary{border:1px solid #cddfed;background:#f7fbff;color:#5f7d9a}.account-content{flex:1;min-height:0;padding:17px 20px 18px;overflow:auto}.account-feedback{display:flex;justify-content:space-between;gap:12px;align-items:center;margin-bottom:12px;padding:9px 12px;border:1px solid #c5e9dc;border-radius:10px;background:#f1fcf7;color:#267b5b;font-size:12px}.account-feedback--error{border-color:#f1cbd1;background:#fff5f6;color:#bf5263}.account-feedback button{border:0;border-radius:7px;background:#fff;color:#3979c8;padding:5px 9px;cursor:pointer;font-size:11px}.account-stat-pills{display:grid;grid-template-columns:repeat(4,minmax(0,1fr));gap:10px;margin-bottom:14px}.account-stat-pills article{display:grid;grid-template-columns:1fr auto;grid-template-rows:auto auto;gap:3px 8px;padding:12px 15px;border:1px solid #d7e8f7;border-radius:13px;background:rgba(255,255,255,.82)}.account-stat-pills span{color:#7b97b2;font-size:11px}.account-stat-pills strong{grid-row:1/3;grid-column:2;color:#3578d4;font-size:23px;line-height:1}.account-stat-pills small{color:#a0b2c2;font-size:10px}.account-stat-pills .is-green strong{color:#22a77d}.account-stat-pills .is-muted strong{color:#7d8fa1}.account-stat-pills .is-cyan strong{color:#18a8ba}.account-layout{display:grid;grid-template-columns:minmax(0,1.65fr) minmax(330px,.72fr);grid-template-areas:"table detail" "policy policy";gap:14px;align-items:stretch}.panel{border:1px solid #d7e7f5;border-radius:15px;background:rgba(255,255,255,.82);box-shadow:0 9px 25px rgba(72,122,167,.07)}.account-table-panel{grid-area:table;display:flex;min-width:0;flex-direction:column;padding:16px}.account-section-head{display:flex;justify-content:space-between;align-items:flex-start;gap:12px}.account-section-head h3{margin:5px 0 3px;color:#294f77;font-size:16px}.account-section-head p{margin:0;color:#8aa0b5;font-size:11px;line-height:1.5}.account-count{padding:5px 8px;border-radius:999px;background:#eaf3ff;color:#4c88d2;font-size:11px;white-space:nowrap}.account-filters{display:flex;gap:8px;margin:13px 0 10px}.account-search{position:relative;display:flex;align-items:center;flex:1;min-width:150px}.account-search input,.account-filters select,.account-form input,.account-form select{width:100%;box-sizing:border-box;border:1px solid #d2e3f1;border-radius:8px;background:#fbfdff;color:#355776;padding:8px 10px;font:inherit;font-size:12px;outline:none}.account-search input{padding-right:28px}.account-search input:focus,.account-filters select:focus,.account-form input:focus,.account-form select:focus{border-color:#74a8e9;box-shadow:0 0 0 3px rgba(73,140,224,.13)}.account-search span{position:absolute;right:10px;color:#8aa4bc}.account-filters select{width:112px;color:#5f7c98}.account-table-wrap{overflow:auto;border:1px solid #e1edf6;border-radius:11px;background:#fbfdff}.account-table{width:100%;min-width:660px;border-collapse:collapse;text-align:left}.account-table th{position:sticky;z-index:1;top:0;padding:10px 9px;background:#f7fbff;color:#7694ae;font-size:11px;font-weight:700;white-space:nowrap}.account-table td{padding:11px 9px;border-top:1px solid #edf3f8;color:#4b6986;font-size:12px;vertical-align:middle}.account-table tbody tr{height:56px;cursor:pointer;transition:background .15s}.account-table tbody tr:hover,.account-table tbody tr.is-selected{background:#f0f7ff}.account-person{display:flex;align-items:center;gap:8px;min-width:125px}.account-person>span:last-child{display:grid;gap:3px;min-width:0}.account-person b{color:#31577d;font-size:12px}.account-person small{display:flex;gap:7px;color:#91a6b8;font-size:10px}.account-person small em{font-style:normal;color:#b88643}.account-avatar{display:grid;place-items:center;flex:0 0 29px;width:29px;height:29px;border-radius:9px;color:#fff;font-size:12px;font-weight:700}.account-avatar--admin{background:linear-gradient(145deg,#8068e8,#5578d9)}.account-avatar--commander{background:linear-gradient(145deg,#3f9ddd,#2878d0)}.account-avatar--field{background:linear-gradient(145deg,#43b89a,#249478)}.account-avatar--large{width:42px;height:42px;border-radius:13px;font-size:17px}.role-tag{display:inline-block;width:max-content;padding:3px 8px;border-radius:999px;font-size:10px;white-space:nowrap}.role-tag--admin{background:#f0ecff;color:#7162c1}.role-tag--commander{background:#e8f3ff;color:#3e79c5}.role-tag--field{background:#e8faf4;color:#2e8c70}.account-table td .account-role-select{width:92px;margin:0;padding:5px 24px 5px 8px;border:1px solid #d9e7f3;border-radius:8px;background:#f8fbff;color:#537493;font-size:11px}.account-status{display:inline-flex;align-items:center;gap:5px;white-space:nowrap}.account-status i{width:6px;height:6px;border-radius:50%;background:#24b584;box-shadow:0 0 0 3px rgba(36,181,132,.12)}.account-status.is-on{color:#2a9876}.account-status.is-off{color:#9aa9b8}.account-status.is-off i{background:#a7b4c0;box-shadow:none}.account-time{color:#8299ae;white-space:nowrap}.account-row-actions{display:flex;gap:5px;flex-wrap:nowrap;min-width:188px}.account-row-actions button{border:0;border-radius:7px;background:#edf5ff;color:#4a83c9;padding:6px 8px;font-size:10px;cursor:pointer;white-space:nowrap}.account-row-actions button:hover{background:#dcecff}.account-row-actions button.is-danger{background:#fff0f2;color:#c55b6a}.account-managed{color:#a2afbc;font-size:10px}.account-empty-row{text-align:center!important;padding:28px!important;color:#91a7ba!important}.account-side{display:contents}.account-profile-card{grid-area:detail;display:flex;height:100%;box-sizing:border-box;flex-direction:column;padding:15px}.role-policy-card{grid-area:policy;padding:15px}.account-section-head--compact{align-items:center}.account-section-head--compact h3{font-size:14px}.account-section-head--compact>span{color:#8ba2b7;font-size:10px}.account-live-dot{display:inline-flex;align-items:center;gap:6px;color:#2a9b79!important}.account-live-dot:before{display:inline-block}.account-live-dot.is-disabled{color:#9aa9b8!important}.account-live-dot.is-disabled:before{background:#a7b4c0;box-shadow:none}.account-profile-main{display:flex;align-items:center;gap:11px;margin-top:14px;padding:11px;border-radius:11px;background:#f6fbff}.account-profile-main>div{display:grid;gap:4px}.account-profile-main strong{color:#315a80;font-size:14px}.account-profile-main span{color:#91a6b9;font-size:11px}.account-detail-grid{display:grid;grid-template-columns:repeat(2,minmax(0,1fr));gap:8px;margin-top:10px}.account-detail-grid div{display:grid;gap:4px;padding:8px 9px;border:1px solid #e5eef6;border-radius:9px;background:#fbfdff}.account-detail-grid span{color:#91a7ba;font-size:10px}.account-detail-grid b{color:#4b6c8a;font-size:11px;font-weight:600}.account-detail-grid b.is-enabled{color:#269676}.account-detail-grid b.is-disabled{color:#a16a73}.account-note{margin:10px 2px 0;color:#7f98ae;font-size:11px;line-height:1.55}.account-detail-actions{display:flex;gap:7px;flex-wrap:wrap;margin-top:auto;padding-top:12px}.account-detail-actions button{border:1px solid #d5e5f3;border-radius:8px;background:#f8fbff;color:#4d7fb9;padding:7px 9px;font-size:10px;cursor:pointer}.account-detail-actions button:hover{border-color:#a9c9eb;background:#edf6ff}.account-empty-detail{display:grid;min-height:160px;place-items:center;color:#91a7ba;font-size:11px}.role-policy-body{display:grid;grid-template-columns:210px minmax(0,1.2fr) minmax(260px,.8fr);gap:12px;margin-top:12px}.role-switcher{display:grid;gap:6px}.role-switcher button{display:grid;grid-template-columns:24px 1fr auto;align-items:center;gap:7px;border:1px solid #d9e8f5;border-radius:9px;background:#fbfdff;color:#7590a8;padding:8px 9px;font:inherit;font-size:11px;text-align:left;cursor:pointer}.role-switcher button>b{color:#9aadc0;font-size:10px}.role-switcher button.active{border-color:#9bc3f2;background:#eaf4ff;color:#3978c9}.role-switcher button.active>b{color:#3978c9}.role-mini-avatar{display:grid;place-items:center;width:20px;height:20px;border-radius:6px;color:#fff;font-size:10px;font-weight:700}.role-policy-detail{padding:12px;border:1px solid #e1edf7;border-radius:11px;background:#fafdff}.role-policy-title{display:flex;gap:8px;align-items:flex-start}.role-policy-title strong{color:#355c80;font-size:12px}.role-policy-title p{margin:4px 0 0;color:#8aa0b4;font-size:10px;line-height:1.5}.role-policy-detail ul{display:grid;grid-template-columns:repeat(2,minmax(0,1fr));gap:7px 12px;margin:12px 0 0;padding:0;list-style:none}.role-policy-detail li{display:flex;gap:6px;color:#607d98;font-size:10px;line-height:1.4}.role-policy-detail li i{font-style:normal;color:#24a780;font-weight:700}.role-member-panel{padding:11px 12px;border:1px solid #e1edf7;border-radius:11px;background:#fbfdff}.role-member-panel>div{display:flex;justify-content:space-between;color:#5b7894;font-size:11px}.role-member-panel>div span{color:#94a7b9;font-size:10px}.role-member-panel ul{display:grid;gap:6px;margin:9px 0 0;padding:0;list-style:none}.role-member-panel li{display:grid;grid-template-columns:24px 1fr 8px;align-items:center;gap:7px;padding:6px;border-radius:8px;cursor:pointer}.role-member-panel li:hover{background:#eef6ff}.role-member-panel li>span:nth-child(2){display:grid;gap:2px}.role-member-panel li b{color:#4d6e8c;font-size:10px}.role-member-panel li small{color:#96a9bb;font-size:9px}.role-member-panel li>i{width:7px;height:7px;border-radius:50%}.role-member-panel li>i.is-on{background:#28b184}.role-member-panel li>i.is-off{background:#a8b5c1}.role-member-panel>p{margin:20px 0;text-align:center;color:#96a9bb;font-size:10px}.account-footnote{margin:10px 3px 0;color:#839bb0;font-size:10px;line-height:1.5}.account-modal-mask{position:fixed;inset:0;z-index:50;display:grid;place-items:center;padding:18px;background:rgba(27,57,82,.32);backdrop-filter:blur(3px)}.account-modal{position:relative;width:min(460px,calc(100vw - 36px));padding:22px;border:1px solid #d4e5f4;border-radius:17px;background:#fff;box-shadow:0 20px 50px rgba(31,68,106,.22)}.account-modal--small{width:min(390px,calc(100vw - 36px))}.account-modal-close{position:absolute;right:13px;top:11px;border:0;background:transparent;color:#8ca4b8;font-size:24px;cursor:pointer}.account-modal h3{margin:6px 0 4px;color:#2c537a;font-size:19px}.account-modal>p{margin:0;color:#8ba0b3;font-size:11px}.account-form{display:grid;gap:12px;margin-top:18px}.account-form label{display:grid;gap:6px;color:#5e7a95;font-size:11px}.account-check{display:flex!important;align-items:center;grid-template-columns:none;gap:7px!important}.account-check input{width:auto}.account-modal-actions{display:flex;justify-content:flex-end;gap:8px;margin-top:20px}.sr-only{position:absolute;width:1px;height:1px;padding:0;margin:-1px;overflow:hidden;clip:rect(0,0,0,0);white-space:nowrap;border:0}@media(max-width:1120px){.account-layout{display:block}.account-side{display:grid;grid-template-columns:repeat(2,minmax(0,1fr));gap:14px;margin-top:14px}.account-profile-card,.role-policy-card{height:auto}.role-policy-body{grid-template-columns:180px minmax(0,1fr)}.role-member-panel{grid-column:1/-1}}@media(max-width:760px){.account-topbar{align-items:flex-start;gap:12px}.account-top-actions{align-items:flex-end;flex-direction:column;gap:7px}.account-current{font-size:10px}.account-stat-pills{grid-template-columns:repeat(2,minmax(0,1fr))}.account-filters{flex-wrap:wrap}.account-search{flex-basis:100%}.account-filters select{flex:1}.account-side{grid-template-columns:1fr}.role-policy-body{grid-template-columns:1fr}.role-member-panel{grid-column:auto}.role-policy-detail ul{grid-template-columns:1fr}.account-row-actions{flex-wrap:wrap;min-width:155px}}@media(prefers-reduced-motion:reduce){.account-table tbody tr{transition:none}}
.account-audit-strip{margin-top:13px;padding-top:12px;border-top:1px solid #e5eff7}.account-audit-head{display:flex;justify-content:space-between;align-items:center;gap:8px}.account-audit-head h4{margin:4px 0 0;color:#3d6384;font-size:12px}.account-audit-head>span{color:#9aabba;font-size:10px}.account-audit-list{display:grid;gap:2px;margin:8px 0 0;padding:0;list-style:none}.account-audit-list li{display:grid;grid-template-columns:7px minmax(0,1fr) auto;align-items:center;gap:7px;padding:6px 5px;border-radius:7px}.account-audit-list li:hover{background:#f2f8fd}.account-audit-status{width:6px;height:6px;border-radius:50%;background:#39b98d}.account-audit-status.is-denied{background:#e66b78}.account-audit-list li>div{display:grid;gap:2px;min-width:0}.account-audit-list strong{overflow:hidden;color:#527695;font-size:10px;text-overflow:ellipsis;white-space:nowrap}.account-audit-list li>div span{overflow:hidden;color:#99abba;font-size:9px;text-overflow:ellipsis;white-space:nowrap}.account-audit-list time{color:#9aabba;font-size:9px;white-space:nowrap}.account-audit-empty{padding:16px 5px 4px;color:#9aabba;font-size:10px}
/* 操作列换行，保留动作可见，不让普通电脑必须横向拖表。 */
.account-row-actions{display:grid;grid-template-columns:repeat(2,max-content);min-width:108px;gap:5px}
.account-person small{flex-wrap:wrap;overflow-wrap:anywhere}
@media(min-width:1121px) and (max-width:1450px){
 .account-layout{grid-template-columns:minmax(0,1fr) 290px;gap:12px}
 .account-table-panel,.account-profile-card{padding:12px}
 .account-table td,.account-table th{padding:9px 7px}
}
</style>
