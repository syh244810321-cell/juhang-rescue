<script setup>
import { ref } from 'vue'
const ssid = ref('')
const pass = ref('')
const status = ref('')
const busy = ref(false)

async function submit() {
  if (!ssid.value.trim()) { status.value = '请填写 WiFi 名称'; return }
  busy.value = true; status.value = '正在提交配网信息...'
  try {
    const res = await new Promise((resolve, reject) => {
      uni.request({
        url: 'http://192.168.4.1/config',
        method: 'POST',
        data: { ssid: ssid.value.trim(), pass: pass.value },
        timeout: 15000,
        success: resolve,
        fail: reject
      })
    })
    if (res.statusCode === 200) {
      status.value = '配网成功！头盔正在连接，热点即将关闭'
    } else {
      status.value = `提交失败（HTTP ${res.statusCode}）`
    }
  } catch (e) {
    status.value = '无法连接头盔热点，请先连 JuhangHelmet'
  }
  busy.value = false
}
</script>

<template>
  <view class="page">
    <view class="card">
      <view class="title">炬航头盔配网</view>
      <view class="step"><text class="num">1</text><text>到手机设置连接头盔热点「JuhangHelmet」（无密码）</text></view>
      <view class="step"><text class="num">2</text><text>回到本页，填写要连的 WiFi 名称和密码</text></view>
      <view class="step"><text class="num">3</text><text>点「开始配网」，头盔自动连接并记住</text></view>
      <input class="field" v-model="ssid" placeholder="WiFi 名称（必填）" />
      <input class="field" v-model="pass" type="password" placeholder="WiFi 密码" />
      <button class="btn" :loading="busy" @click="submit">开始配网</button>
      <text v-if="status" class="state">{{ status }}</text>
    </view>
  </view>
</template>

<style>
.page { min-height: 100vh; background: #071522; color: #e8f0f7; padding: 28rpx; }
.card { background: #0c2435; border: 1rpx solid #28516b; border-radius: 16rpx; padding: 28rpx; margin-top: 20rpx; }
.title { font-size: 40rpx; color: #54d8ff; font-weight: bold; margin-bottom: 24rpx; }
.step { display: flex; gap: 14rpx; align-items: flex-start; margin-bottom: 18rpx; font-size: 26rpx; color: #b8c9d7; }
.step .num { width: 36rpx; height: 36rpx; border-radius: 50%; background: #1a6b87; color: #fff; text-align: center; line-height: 36rpx; font-size: 22rpx; flex-shrink: 0; }
.field { width: 100%; background: #102b3d; border: 1rpx solid #3a6077; border-radius: 10rpx; color: #e8f0f7; padding: 18rpx; font-size: 28rpx; margin-bottom: 18rpx; box-sizing: border-box; }
.btn { background: #38d4ff; color: #042433; border: 0; border-radius: 10rpx; margin-top: 8rpx; }
.state { display: block; color: #8eb0c4; font-size: 24rpx; margin-top: 16rpx; }
</style>
