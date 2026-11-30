import { defineConfig } from 'vite'
import vue from '@vitejs/plugin-vue'
import { createReadStream, readdirSync, readFileSync } from 'node:fs'
import { resolve, relative, sep } from 'node:path'

// Cesium workers/assets are served locally; never rely on a runtime SDK CDN.
function cesiumAssets() {
  const root = resolve('node_modules/cesium/Build/Cesium')
  const folders = ['Workers', 'ThirdParty', 'Assets', 'Widgets']
  const walk = dir => readdirSync(dir, { withFileTypes: true }).flatMap(entry => {
    const path = resolve(dir, entry.name)
    return entry.isDirectory() ? walk(path) : [path]
  })
  return {
    name: 'juhang-cesium-assets',
    configureServer(server) {
      server.middlewares.use('/cesium/', (req, res, next) => {
        let path
        try { path = resolve(root, '.' + decodeURIComponent((req.url || '').split('?')[0])) } catch { return next() }
        const rel = relative(root, path)
        if (rel.startsWith('..') || !folders.includes(rel.split(sep)[0])) return next()
        const mime = { js: 'application/javascript', json: 'application/json', css: 'text/css', png: 'image/png', jpg: 'image/jpeg', svg: 'image/svg+xml', wasm: 'application/wasm' }
        res.setHeader('Content-Type', mime[path.split('.').pop()] || 'application/octet-stream')
        const stream = createReadStream(path)
        stream.on('error', () => { if (!res.headersSent) next(); else res.end() })
        stream.pipe(res)
      })
    },
    generateBundle() {
      for (const folder of folders) for (const path of walk(resolve(root, folder))) {
        this.emitFile({ type: 'asset', fileName: 'cesium/' + relative(root, path).split(sep).join('/'), source: readFileSync(path) })
      }
    },
  }
}

// 本地演示便利插件（仅开发服务器生效，且仅在 VITE_DEMO_DATA=true 时启用）：
// 文档请求若缺少 ?demo=1，自动 302 补上，避免查询参数丢失导致演示数据不生效。
// 生产构建（npm run build）走 generateBundle，不受此插件影响。
function demoQueryGuard() {
  return {
    name: 'juhang-demo-query-guard',
    configureServer(server) {
      server.middlewares.use((req, res, next) => {
        if (process.env.VITE_DEMO_DATA !== 'true') return next()
        if (req.method !== 'GET') return next()
        const accept = String(req.headers.accept || '')
        if (!accept.includes('text/html')) return next()
        const url = req.url || '/'
        if (url.startsWith('/@') || url.startsWith('/src/') || url.startsWith('/node_modules/') || url.startsWith('/cesium/')) return next()
        if (/[?&]demo=1(&|$)/.test(url)) return next()
        const [pathname, query] = url.split('?')
        const target = query ? `${pathname}?${query}&demo=1` : `${pathname}?demo=1`
        res.writeHead(302, { Location: target })
        res.end()
      })
    },
  }
}

export default defineConfig({
  plugins: [vue(), cesiumAssets(), demoQueryGuard()],
  server: {
    proxy: {
      '/api': {
        target: process.env.VITE_API_TARGET || 'http://127.0.0.1:8080',
        changeOrigin: true,
        secure: false, // allow self-signed https backend (dev only)
      },
      '/tts-out': {
        target: process.env.VITE_API_TARGET || 'http://127.0.0.1:8080',
        changeOrigin: true,
        secure: false, // allow self-signed https backend (dev only)
      },
    },
  },
})
