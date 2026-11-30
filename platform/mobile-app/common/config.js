// 后端已部署到 VPS，H5 预览与 App 都统一走 HTTPS 公网地址。
// 如需本地联调，把对应变量临时改回 http://127.0.0.1:8080/api 即可。
// H5 预览（PC 浏览器 / HBuilderX 内置浏览器 / 电脑）默认走 IP 入口，避免 juhangrescue.duckdns.org
// 域名在 PC/部分运营商网络被 RST 而调不通。自签证书首次访问会被浏览器拦截，提示"您的连接不是私密连接"时
// 直接点"高级"→"继续前往 47.97.71.57（不安全）"即可。
// 2026-10-19：队友 VPS(47.97.71.57:8443) 后端进程挂了（网关 8080 报 upstream connect failed），
// 临时切回我们自己的服务器；其 /api/auth/login 返回格式与 App 期望完全一致（token/role），已实测可登录。
const H5_API_BASE = 'https://120.26.52.141:8081/api'
// 移动端（运行到手机 / 模拟器 / 自定义基座）默认地址：
const MOBILE_API_BASE = 'https://47.97.71.57:8443/api'

export const API_BASE = process.env.UNI_PLATFORM === 'h5' ? H5_API_BASE : MOBILE_API_BASE

// App 音视频会议复用 web-admin 的 H5 页面（与网页端共用同一 LiveKit 房间即可互通）。
// 真机视频通话必须走 HTTPS：Android WebView 在 http:// 非安全源下会禁止摄像头/麦克风（getUserMedia）。
// 后端已配 HTTPS 双端口：http://26.99.57.246:8080（保留原端口）+ https://26.99.57.246:8443（新增）。
// App 房间页改用 https 端口，成为安全上下文，摄像头/麦克风才可用。
// ⚠️ 自签证书需手机安装并信任（见交付说明）；且本 App 已声明 networkSecurityConfig 信任用户 CA 才能被 WebView 接受。
export const LIVE_ROOM_WEB_URL = 'https://47.97.71.57:8443/'

// 留空时，H5 通话页使用自身同源的 /api（适合 Vite 代理 + HTTPS 隧道）。
// 只有 H5 与后端分开部署时才填写 HTTPS API 地址。
export const LIVE_ROOM_API_BASE = ''
