@echo off
cd /d "%~dp0"
powershell -NoProfile -File limits.ps1 358  || exit /b 1
exit /b 0
