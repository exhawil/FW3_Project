@echo off
cd /d "%~dp0"
powershell -NoProfile -File width.ps1 345 2 192,199,210,211 04-random,03-hard,02-medium,01-easy || exit /b 1
exit /b 0
