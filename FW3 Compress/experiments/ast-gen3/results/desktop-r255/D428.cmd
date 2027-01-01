@echo off
cd /d "%~dp0"
powershell -NoProfile -File mixedlog.ps1 428 1 257 || exit /b 1
exit /b 0
