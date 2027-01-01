@echo off
cd /d "%~dp0"
powershell -NoProfile -File log.ps1 409 1 219,251 01-easy,02-medium,03-hard,04-random || exit /b 1
exit /b 0
