<script>
import { hasSessionToken } from './utils/auth.js'
import { initMeetingInvite, closeMeetingInvite } from './utils/meetingInvite.js'
export default {
  onLaunch() {
    console.log('炬航移动指挥端启动')
    if (!hasSessionToken()) uni.reLaunch({ url: '/pages/login/login' })
    else initMeetingInvite()
  },
  onShow() {
    if (hasSessionToken()) initMeetingInvite()
  },
  onHide() {
    closeMeetingInvite()
  },
}
</script>

<style>
page {
  --app-bg: #f4f6f8;
  --surface: #ffffff;
  --ink: #172033;
  --muted: #667085;
  --soft: #eef2f6;
  --line: #e5eaf0;
  --primary: #2457e6;
  --primary-soft: #eaf0ff;
  --cyan: #16a6b6;
  --danger: #e5484d;
  --danger-soft: #fff0f1;
  --warning: #d98218;
  --warning-soft: #fff5e8;
  --success: #178c61;
  --success-soft: #eaf8f2;
  --navy: #101b2d;
  min-height: 100%;
  background: var(--app-bg);
  color: var(--ink);
  font-family: "HarmonyOS Sans SC", "PingFang SC", "Microsoft YaHei", sans-serif;
}

view, text, image, button, input, textarea { box-sizing: border-box; }
/* 按钮全局居中：uni-app button 默认 vertical-align:baseline，line-height 1.5，文字会偏上；这里统一用 flex 居中。
   注意：display 从 inline-block 改成 inline-flex，对小程序/H5 渲染无副作用，已设 padding:0 的按钮宽度不变。 */
button { margin: 0; line-height: 1; font-weight: inherit; display: inline-flex; align-items: center; justify-content: center; vertical-align: middle; }
button::after { border: 0; }

.screen {
  min-height: 100vh;
  background: var(--app-bg);
  color: var(--ink);
  padding: calc(var(--status-bar-height) + 26rpx) 28rpx 52rpx;
}

.surface {
  background: var(--surface);
  border: 1rpx solid var(--line);
  border-radius: 28rpx;
  box-shadow: 0 10rpx 32rpx rgba(23, 32, 51, .055);
}

.screen-head {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 20rpx;
  min-height: 76rpx;
  margin-bottom: 24rpx;
}

.screen-title { display: block; color: var(--ink); font-size: 42rpx; font-weight: 760; line-height: 1.2; }
.screen-subtitle { display: block; margin-top: 8rpx; color: var(--muted); font-size: 23rpx; line-height: 1.45; }

.section-heading {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 18rpx;
  margin: 34rpx 2rpx 18rpx;
}
.section-heading > text:first-child { color: var(--ink); font-size: 30rpx; font-weight: 720; }
.section-heading > text:last-child { color: var(--muted); font-size: 22rpx; }

.primary-button,
.secondary-button {
  min-height: 84rpx;
  padding: 0 28rpx;
  border-radius: 18rpx;
  font-size: 27rpx;
  font-weight: 650;
}
.primary-button { color: #fff; background: var(--primary); box-shadow: 0 8rpx 20rpx rgba(36, 87, 230, .2); }
.secondary-button { color: var(--primary); background: var(--primary-soft); }
.primary-button[disabled], .secondary-button[disabled] { opacity: .46; }

.status-dot {
  display: inline-block;
  width: 12rpx;
  height: 12rpx;
  margin-right: 8rpx;
  border-radius: 50%;
  background: var(--success);
}

.empty-panel {
  display: flex;
  flex-direction: column;
  align-items: center;
  justify-content: center;
  min-height: 300rpx;
  padding: 38rpx 30rpx;
  text-align: center;
}
.empty-panel image { width: 82rpx; height: 82rpx; margin-bottom: 18rpx; }
.empty-panel strong { color: var(--ink); font-size: 29rpx; }
.empty-panel text { max-width: 520rpx; margin-top: 10rpx; color: var(--muted); font-size: 23rpx; line-height: 1.55; }

.numeric { font-variant-numeric: tabular-nums; }

@media (prefers-reduced-motion: reduce) {
  *, *::before, *::after { animation-duration: .01ms !important; animation-iteration-count: 1 !important; transition-duration: .01ms !important; }
}
</style>
