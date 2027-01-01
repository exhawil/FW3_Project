@echo off
cd /d "%~dp0"
powershell -NoProfile -File check.ps1 354  || exit /b 1
powershell -NoProfile -File suffix.ps1 354 || exit /b 2
exit /b 0
