@echo off
cd /d "%~dp0"
set VITE_DEMO_DATA=true
set VITE_DEMO_AUTH=true
set VITE_API_BASE=
set VITE_AMAP_KEY=68a1a4266621c6c5cf090ee6032ee17c
set VITE_AMAP_SECURITY_CODE=
set VITE_CESIUM_TERRAIN_URL=
set VITE_CESIUM_IMAGERY_URL=https://tile.openstreetmap.de/{z}/{x}/{y}.png
set VITE_CESIUM_ROADS_URL=https://tile.openstreetmap.de/{z}/{x}/{y}.png
set VITE_CESIUM_ION_TOKEN=
set VITE_CESIUM_ION_IMAGERY_ASSET_ID=
set VITE_GIS_PLACES_URL=
echo Starting JuHang Rescue demo site on http://localhost:4321/?demo=1
"C:\Users\Administrator\.workbuddy\binaries\node\versions\22.22.2-3\node.exe" "C:\Users\Administrator\.workbuddy\binaries\node\versions\22.22.2-3\node_modules\npm\bin\npm-cli.js" run dev -- --host 127.0.0.1 --port 4321
pause