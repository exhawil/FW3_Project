@echo off
cd /d "%~dp0"
powershell -NoProfile -File race.ps1 342 1 209,208,207,199 04-random,03-hard,02-medium,01-easy || exit /b 1
exit /b 0
