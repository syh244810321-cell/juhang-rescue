@echo off
cd /d "%~dp0"
set HX_APP_ROOT=D:\HBuilderX.5.24.2026081301\HBuilderX
set UNI_PLATFORM=h5
set UNI_INPUT_DIR=%cd%
set UNI_OUTPUT_DIR=%cd%\unpackage\dist\dev\h5
set NODE_PATH=D:\HBuilderX.5.24.2026081301\HBuilderX\plugins\uniapp-cli-vite\node_modules
"D:\HBuilderX.5.24.2026081301\HBuilderX\plugins\node18\node.exe" "D:\HBuilderX.5.24.2026081301\HBuilderX\plugins\uniapp-cli-vite\node_modules\vite\bin\vite.js" --config "D:\HBuilderX.5.24.2026081301\HBuilderX\plugins\uniapp-cli-vite\vite.config.js" --port 5173 --host 127.0.0.1
