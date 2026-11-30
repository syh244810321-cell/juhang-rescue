export function sameOriginMapUrl(value, origin) {
  if (!value) return ''
  const url = new URL(value, origin)
  if (url.origin !== origin) throw new Error('正式地图只允许同源自建服务，第三方地形需另行授权')
  return url.href
}
export function mapResourceUrl(value, origin, onlineAllowed = false) {
  if (!value) return ''
  const url = new URL(value, origin)
  if (url.origin !== origin && onlineAllowed !== true) return ''
  if (url.origin !== origin && url.protocol !== 'https:') throw new Error('外部地图服务必须使用 HTTPS')
  return url.href.replaceAll('%7B', '{').replaceAll('%7D', '}')
}
