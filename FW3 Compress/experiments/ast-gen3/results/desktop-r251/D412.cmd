@echo off
cd /d "%~dp0"
powershell -NoProfile -File p254.ps1 412 2 254,219 04-random,03-hard,02-medium,01-easy || exit /b 1
exit /b 0
