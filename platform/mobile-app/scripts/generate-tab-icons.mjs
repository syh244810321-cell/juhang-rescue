import { mkdir } from 'node:fs/promises'
import { fileURLToPath } from 'node:url'
import { createRequire } from 'node:module'
import path from 'node:path'

const require = createRequire(import.meta.url)
const sharp = require(path.join(process.env.NODE_PATH, 'sharp'))
const here = path.dirname(fileURLToPath(import.meta.url))
const output = path.resolve(here, '../static/tabbar')
await mkdir(output, { recursive: true })

const icons = {
  home: '<path d="M3 10.5 12 3l9 7.5V21h-6v-6H9v6H3V10.5Z"/>',
  map: '<path d="m3 6 5-3 8 3 5-3v15l-5 3-8-3-5 3V6Zm5-3v15m8-12v15"/>',
  alert: '<path d="M12 3 2.8 20h18.4L12 3Zm0 6v4m0 3.5h.01"/>',
  chart: '<path d="M4 19V5m0 14h16M7 15l3-4 3 2 4-6"/>',
}

for (const [name, body] of Object.entries(icons)) {
  for (const [suffix, color] of [['', '#8A94A6'], ['-active', '#2457E6']]) {
    const svg = `<svg xmlns="http://www.w3.org/2000/svg" width="72" height="72" viewBox="0 0 24 24" fill="none" stroke="${color}" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round">${body}</svg>`
    await sharp(Buffer.from(svg)).resize(72, 72).png().toFile(path.join(output, `${name}${suffix}.png`))
  }
}
