param(
  [switch]$Build,
  [int]$Port = 4321
)

$ErrorActionPreference = 'Stop'

# 演示模式只使用 web-admin/src/composables/demoData.js 的内存数据：
# 不连接后端、不写数据库、不向真实设备下发指令。
$env:VITE_DEMO_DATA = 'true'
$env:VITE_DEMO_AUTH = 'true'
$env:VITE_API_BASE = ''
$env:VITE_AMAP_KEY = ''
$env:VITE_AMAP_SECURITY_CODE = ''
$env:VITE_CESIUM_TERRAIN_URL = ''
$env:VITE_CESIUM_IMAGERY_URL = ''
$env:VITE_CESIUM_ION_TOKEN = ''
$env:VITE_CESIUM_ION_IMAGERY_ASSET_ID = ''
$env:VITE_GIS_PLACES_URL = ''

Write-Host '炬航搜救协同平台 · team-primary-final-gis-v3.1-places-camera-20261003'
Write-Host '范围：本地网页演示数据；后端、数据库和真实设备均不会被启动或修改。'

if ($Build) {
  npm run build
  exit $LASTEXITCODE
}

Write-Host 'GIS 默认不联网；阅读提示并手动启用后请求虚构演示区域相关的公共 DEM/OSM 瓦片。'
Write-Host "打开：http://127.0.0.1:$Port/?demo=1&version=team-primary-final-gis-v3.1-places-camera-20261003"
npm run dev -- --host 127.0.0.1 --port $Port
