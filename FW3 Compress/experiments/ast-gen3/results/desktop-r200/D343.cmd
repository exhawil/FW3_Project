@echo off
cd /d "%~dp0"
powershell -NoProfile -File paired.ps1 343 2 192,199,210 01-easy,02-medium,03-hard,04-random || exit /b 1
exit /b 0
