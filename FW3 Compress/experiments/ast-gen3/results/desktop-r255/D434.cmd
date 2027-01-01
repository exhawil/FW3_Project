@echo off
cd /d "%~dp0"
powershell -NoProfile -File standard.ps1 434 2 257,254 04-random,03-hard,02-medium,01-easy || exit /b 1
exit /b 0
