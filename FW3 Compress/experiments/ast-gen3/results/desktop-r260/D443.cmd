@echo off
cd /d "%~dp0"
powershell -NoProfile -File observe.ps1 443 3 254,255,258 easy_lead,mixed_lead || exit /b 1
exit /b 0
