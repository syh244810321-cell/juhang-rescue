<script setup>
import { computed, getCurrentInstance, nextTick, onMounted, onUnmounted, watch } from 'vue'

const props = defineProps({
  series: { type: Array, default: () => [] },
  labels: { type: Array, default: () => [] },
  height: { type: Number, default: 156 },
  emptyText: { type: String, default: '该时段暂无设备上报' },
  ariaLabel: { type: String, default: '数据趋势图' },
})

const instance = getCurrentInstance()
const canvasId = `trend-chart-${instance.uid}`
const validSeries = computed(() => props.series.map(item => ({ ...item, data: (item.data || []).map(Number).filter(Number.isFinite) })).filter(item => item.data.length))
const hasData = computed(() => validSeries.value.some(item => item.data.length >= 2))
let resizeHandler

function drawGrid(ctx, width, height, padding) {
  ctx.setStrokeStyle('#e7ecf2')
  ctx.setLineWidth(1)
  for (let i = 0; i < 4; i += 1) {
    const y = padding.top + ((height - padding.top - padding.bottom) * i / 3)
    ctx.beginPath()
    ctx.moveTo(padding.left, y)
    ctx.lineTo(width - padding.right, y)
    ctx.stroke()
  }
}

function draw() {
  nextTick(() => {
    const query = uni.createSelectorQuery().in(instance.proxy)
    query.select(`#${canvasId}`).boundingClientRect(rect => {
      if (!rect || !rect.width) return
      const width = rect.width
      const height = rect.height || props.height
      const padding = { top: 12, right: 8, bottom: 22, left: 8 }
      const ctx = uni.createCanvasContext(canvasId, instance.proxy)
      ctx.clearRect(0, 0, width, height)
      drawGrid(ctx, width, height, padding)

      const allValues = validSeries.value.flatMap(item => item.data)
      if (!hasData.value || !allValues.length) { ctx.draw(); return }
      let min = Math.min(...allValues)
      let max = Math.max(...allValues)
      const span = Math.max(1, max - min)
      min -= span * .12
      max += span * .12
      const plotWidth = width - padding.left - padding.right
      const plotHeight = height - padding.top - padding.bottom

      validSeries.value.forEach((item, seriesIndex) => {
        const points = item.data.map((value, index) => ({
          x: padding.left + (item.data.length === 1 ? plotWidth : plotWidth * index / (item.data.length - 1)),
          y: padding.top + (max - value) / (max - min) * plotHeight,
        }))
        if (item.fill && points.length > 1) {
          const gradient = ctx.createLinearGradient(0, padding.top, 0, height - padding.bottom)
          gradient.addColorStop(0, item.fill)
          gradient.addColorStop(1, 'rgba(36,87,230,0)')
          ctx.beginPath()
          ctx.moveTo(points[0].x, height - padding.bottom)
          points.forEach(point => ctx.lineTo(point.x, point.y))
          ctx.lineTo(points[points.length - 1].x, height - padding.bottom)
          ctx.closePath()
          ctx.setFillStyle(gradient)
          ctx.fill()
        }
        if (typeof ctx.setLineDash === 'function') ctx.setLineDash(item.dashed ? [5, 4] : [])
        ctx.beginPath()
        points.forEach((point, index) => index ? ctx.lineTo(point.x, point.y) : ctx.moveTo(point.x, point.y))
        ctx.setStrokeStyle(item.color || '#2457e6')
        ctx.setLineWidth(item.width || 2.4)
        ctx.setLineCap('round')
        ctx.setLineJoin('round')
        ctx.stroke()
        if (typeof ctx.setLineDash === 'function') ctx.setLineDash([])
        const last = points[points.length - 1]
        ctx.beginPath()
        if (seriesIndex % 2) ctx.rect(last.x - 3, last.y - 3, 6, 6)
        else ctx.arc(last.x, last.y, 3.5, 0, Math.PI * 2)
        ctx.setFillStyle(item.color || '#2457e6')
        ctx.fill()
      })

      if (props.labels.length) {
        ctx.setFillStyle('#8a94a6')
        ctx.setFontSize(10)
        ctx.setTextAlign('left')
        ctx.fillText(String(props.labels[0] || ''), padding.left, height - 4)
        ctx.setTextAlign('right')
        ctx.fillText(String(props.labels[props.labels.length - 1] || ''), width - padding.right, height - 4)
      }
      ctx.draw()
    }).exec()
  })
}

watch(() => [props.series, props.labels, props.height], draw, { deep: true })
onMounted(() => {
  draw()
  resizeHandler = () => draw()
  if (uni.onWindowResize) uni.onWindowResize(resizeHandler)
})
onUnmounted(() => { if (resizeHandler && uni.offWindowResize) uni.offWindowResize(resizeHandler) })
</script>

<template>
  <view class="trend-wrap" :aria-label="ariaLabel">
    <canvas :id="canvasId" :canvas-id="canvasId" class="trend-canvas" :style="{ height: `${height}px` }" />
    <view v-if="!hasData" class="trend-empty"><text>{{ emptyText }}</text></view>
  </view>
</template>

<style>
.trend-wrap { position: relative; width: 100%; }
.trend-canvas { display: block; width: 100%; }
.trend-empty { position: absolute; inset: 0; display: flex; align-items: center; justify-content: center; padding-top: 6rpx; }
.trend-empty text { padding: 10rpx 18rpx; border-radius: 99rpx; color: #8a94a6; background: rgba(244, 246, 248, .92); font-size: 21rpx; }
</style>
