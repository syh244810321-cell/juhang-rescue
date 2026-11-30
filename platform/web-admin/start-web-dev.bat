@echo off
cd /d "%~dp0"
set "NODE_TLS_REJECT_UNAUTHORIZED=0"
set "VITE_API_TARGET=https://47.97.71.57:8443"
echo [juhang] starting vite dev server on port 5180 ...
"C:\Program Files\nodejs\node.exe" "node_modules\vite\bin\vite.js" --port 5180 --strictPort --host 127.0.0.1 > "vite-dev.log" 2>&1
echo [juhang] vite exited with code %ERRORLEVEL%
