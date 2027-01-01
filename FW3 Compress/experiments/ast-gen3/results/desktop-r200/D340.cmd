@echo off
cd /d "%~dp0"
powershell -NoProfile -File trace.ps1 340 2 199,201,202,203 01-easy,02-medium || exit /b 1
exit /b 0
