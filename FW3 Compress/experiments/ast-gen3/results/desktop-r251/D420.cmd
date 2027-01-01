@echo off
cd /d "%~dp0"
powershell -NoProfile -File mixedlog.ps1 420 1 254 || exit /b 1
exit /b 0
