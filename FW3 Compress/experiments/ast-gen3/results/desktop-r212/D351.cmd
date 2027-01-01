@echo off
cd /d "%~dp0"
powershell -NoProfile -File back.ps1 351 1 210,213,214,215 04-random,03-hard,02-medium,01-easy || exit /b 1
exit /b 0
