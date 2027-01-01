@echo off
cd /d "%~dp0"
powershell -NoProfile -File p253.ps1 411 2 219,253 01-easy,02-medium,03-hard,04-random || exit /b 1
exit /b 0
