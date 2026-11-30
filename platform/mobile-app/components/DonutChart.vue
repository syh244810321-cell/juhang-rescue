<script setup>
import { computed } from 'vue'

const props = defineProps({
  items: { type: Array, default: () => [] },
  centerLabel: { type: String, default: '总数' },
})
const total = computed(() => props.items.reduce((sum, item) => sum + Number(item.value || 0), 0))
const chartBackground = computed(() => {
  if (!total.value) return 'conic-gradient(#e7ecf2 0 100%)'
  let cursor = 0
  const parts = props.items.filter(item => Number(item.value) > 0).map(item => {
    const start = cursor
    cursor += Number(item.value) / total.value * 100
    return `${item.color} ${start}% ${cursor}%`
  })
  return `conic-gradient(${parts.join(',')})`
})
</script>

<template>
  <view class="donut-layout">
    <view class="donut" :style="{ background: chartBackground }" :aria-label="`${centerLabel} ${total}`">
      <view class="donut-hole"><strong class="numeric">{{ total }}</strong><text>{{ centerLabel }}</text></view>
    </view>
    <view class="donut-legend">
      <view v-for="item in items" :key="item.label"><text class="legend-dot" :style="{ background: item.color }"></text><text>{{ item.label }}</text><strong class="numeric">{{ item.value }}</strong></view>
    </view>
  </view>
</template>

<style>
.donut-layout { display: flex; align-items: center; gap: 28rpx; }
.donut { width: 176rpx; height: 176rpx; flex: 0 0 176rpx; padding: 25rpx; border-radius: 50%; }
.donut-hole { display: flex; width: 100%; height: 100%; align-items: center; justify-content: center; flex-direction: column; border-radius: 50%; background: #fff; }
.donut-hole strong { color: #172033; font-size: 36rpx; line-height: 1; }
.donut-hole text { margin-top: 7rpx; color: #667085; font-size: 19rpx; }
.donut-legend { display: flex; min-width: 0; flex: 1; flex-direction: column; gap: 13rpx; }
.donut-legend view { display: flex; align-items: center; gap: 10rpx; color: #667085; font-size: 21rpx; }
.donut-legend view > text:nth-child(2) { flex: 1; overflow: hidden; text-overflow: ellipsis; white-space: nowrap; }
.donut-legend strong { color: #172033; font-size: 22rpx; }
.legend-dot { width: 13rpx; height: 13rpx; flex: 0 0 13rpx; border-radius: 4rpx; }
</style>
