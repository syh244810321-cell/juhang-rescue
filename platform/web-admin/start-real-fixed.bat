@echo off
cd /d "%~dp0"
title JuHang Rescue Web (REAL MODE)

echo ==================================================
echo   JuHang Rescue Web - REAL MODE (fixed launcher)
echo   URL : http://127.0.0.1:4321/
echo   API : /api proxied to http://127.0.0.1:8080
echo   Login: admin / rescue2026
echo ==================================================
echo.

rem --- Real mode: demo switches MUST be false. ---
rem Verified on this machine: vars already present in process.env are NOT
rem overwritten by .env files, so these lines take precedence over .env.local.
rem Do NOT set VITE_AMAP_KEY here, or it would blank the AMap key.
set VITE_DEMO_DATA=false
set VITE_DEMO_AUTH=false
set VITE_API_BASE=
set VITE_API_TARGET=http://127.0.0.1:8080

rem --- Start backend if not already listening on :8080 ---
set "BACKEND_UP="
for /f "tokens=3" %%A in ('netstat -ano ^| findstr /r /c:":8080 .*LISTENING"') do set "BACKEND_UP=1"

if defined BACKEND_UP (
  echo [auto] backend already listening on :8080
) else (
  echo [auto] backend not listening - starting it ...
  start "JuHangBackend" /D "C:\juhang-real-run" cmd /c "launch-backend.bat"
  echo [auto] waiting 30s for Spring Boot ...
  timeout /t 30 /nobreak > nul
)

echo.
echo [run] starting vite dev server on :4321 ...
"C:\Users\Administrator\.workbuddy\binaries\node\versions\22.22.2-6\node.exe" "C:\Users\Administrator\.workbuddy\binaries\node\versions\22.22.2-6\node_modules\npm\bin\npm-cli.js" run dev -- --host 127.0.0.1 --port 4321
pause
