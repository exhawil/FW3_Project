@echo off
cd /d "%~dp0"
powershell -NoProfile -File writes.ps1 444 4 255,258 02-medium || exit /b 1
exit /b 0
