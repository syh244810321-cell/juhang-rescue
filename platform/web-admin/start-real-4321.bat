@echo off
cd /d "%~dp0"
title JuHang Rescue Web (REAL MODE)
echo ==================================================
echo   JuHang Rescue Web - REAL MODE (not demo)
echo   URL : http://localhost:4321/
echo   API : proxied to http://127.0.0.1:8080
echo   Config: .env.local (VITE_DEMO_DATA=false)
echo ==================================================
echo.
echo [NOTE] Backend must be running on 127.0.0.1:8080 first.
echo.
"C:\Users\Administrator\.workbuddy\binaries\node\versions\22.22.2-3\node.exe" "C:\Users\Administrator\.workbuddy\binaries\node\versions\22.22.2-3\node_modules\npm\bin\npm-cli.js" run dev -- --host 127.0.0.1 --port 4321
pause
