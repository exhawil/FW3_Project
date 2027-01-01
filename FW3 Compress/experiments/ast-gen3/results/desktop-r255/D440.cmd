@echo off
cd /d "%~dp0"
powershell -NoProfile -File standard.ps1 440 2 254,259 01-easy,02-medium,03-hard,04-random || exit /b 1
exit /b 0
