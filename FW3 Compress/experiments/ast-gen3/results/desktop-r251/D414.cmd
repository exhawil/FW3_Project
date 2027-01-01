@echo off
cd /d "%~dp0"
powershell -NoProfile -File check.ps1 414  || exit /b 1
powershell -NoProfile -File edge.ps1 414 || exit /b 2
exit /b 0
