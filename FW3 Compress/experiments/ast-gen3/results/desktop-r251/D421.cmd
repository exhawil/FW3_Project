@echo off
cd /d "%~dp0"
powershell -NoProfile -File layoutlog.ps1 421 1 254 || exit /b 1
exit /b 0
