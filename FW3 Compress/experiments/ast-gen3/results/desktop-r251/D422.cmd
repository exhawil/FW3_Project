@echo off
cd /d "%~dp0"
powershell -NoProfile -File kill.ps1 422  || exit /b 1
exit /b 0
