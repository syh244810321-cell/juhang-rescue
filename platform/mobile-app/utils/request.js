// 统一请求封装：所有页面走这里，错误处理 / toast 集中
import { API_BASE } from '../common/config.js'
import { clearSessionToken, getSessionToken } from './auth.js'

// 防止“无法连接后台”在短时间内被并发请求刷成一堆 toast
let lastConnToastAt = 0

export function request(path, method = 'GET', data, opts = {}) {
  const silent = !!opts.silent
  return new Promise((resolve, reject) => {
    uni.request({
      url: `${API_BASE}${path}`,
      method,
      data,
      header: { 'content-type': 'application/json', ...(getSessionToken() ? { Authorization: `Bearer ${getSessionToken()}` } : {}) },
      success: (res) => {
        if (res.statusCode === 204) return resolve(null)
        if (res.statusCode >= 200 && res.statusCode < 300) return resolve(res.data)
        if (res.statusCode === 401) {
          clearSessionToken()
          uni.reLaunch({ url: '/pages/login/login' })
        }
        const message = res.statusCode === 401
          ? '登录已失效，请重新登录'
          : (res?.data?.message || `请求失败(${res.statusCode})`)
        if (!silent) uni.showToast({ title: message, icon: 'none' })
        reject(new Error(message))
      },
      fail: (err) => {
        const now = Date.now()
        if (!silent && now - lastConnToastAt > 3000) {
          lastConnToastAt = now
          uni.showToast({ title: '无法连接后台', icon: 'none' })
        }
        reject(err)
      },
    })
  })
}
