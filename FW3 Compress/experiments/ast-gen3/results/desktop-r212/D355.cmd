@echo off
cd /d "%~dp0"
powershell -NoProfile -File pairs.ps1 355 2 219,210 04-random,03-hard,02-medium,01-easy || exit /b 1
exit /b 0
