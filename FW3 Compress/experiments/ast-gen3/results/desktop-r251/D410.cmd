@echo off
cd /d "%~dp0"
powershell -NoProfile -File screen.ps1 410 1 219,252,253 04-random,03-hard,02-medium,01-easy || exit /b 1
exit /b 0
