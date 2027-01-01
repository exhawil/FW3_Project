@echo off
cd /d "%~dp0"
powershell -NoProfile -File libraries.ps1 346 2 199,211,210,192 || exit /b 1
exit /b 0
