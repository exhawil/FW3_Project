@echo off
cd /d "%~dp0"
powershell -NoProfile -File p254.ps1 413 2 219,254 01-easy,02-medium,03-hard,04-random || exit /b 1
exit /b 0
