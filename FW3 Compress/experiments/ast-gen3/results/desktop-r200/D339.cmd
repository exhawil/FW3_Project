@echo off
cd /d "%~dp0"
powershell -NoProfile -File trace.ps1 339 2 192,199 01-easy,02-medium || exit /b 1
exit /b 0
