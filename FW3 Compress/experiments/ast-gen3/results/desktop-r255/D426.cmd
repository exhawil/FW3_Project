@echo off
cd /d "%~dp0"
powershell -NoProfile -File mixedlog.ps1 426 1 256 || exit /b 1
exit /b 0
