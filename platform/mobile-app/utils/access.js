import { computed, ref } from 'vue'
import { request } from './request.js'
import { getSessionToken } from './auth.js'

const profile = ref(null), boundDevices = ref([])
let pending, checkedToken = '', checkedAt = 0
const canCommand = computed(() => ['ADMIN', 'COMMANDER'].includes(profile.value?.role))
const isField = computed(() => profile.value?.role === 'FIELD')
async function refreshAccess() {
  const token = getSessionToken()
  if (token === checkedToken && Date.now() - checkedAt < 15000) return
  if (pending) return pending
  profile.value = null; boundDevices.value = []
  pending = (async () => {
    try {
      const me = await request('/auth/me')
      const bindings = await request('/wearable-bindings')
      if (getSessionToken() !== token) return
      profile.value = me
      boundDevices.value = bindings.filter(b => b.wearerAccount === me.username).flatMap(b => [b.helmetId, b.wristbandId])
      checkedToken = token; checkedAt = Date.now()
    } finally { pending = null }
  })()
  return pending
}
function canFeedback(task) {
  return task.deliveryStatus === 'ACKED' && ['PENDING', 'IN_PROGRESS'].includes(task.status)
    && (canCommand.value || (isField.value && boundDevices.value.includes(task.assignedDeviceId)))
}
export function useAccess() { return { profile, boundDevices, canCommand, isField, refreshAccess, canFeedback } }
