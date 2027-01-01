@echo off
cd /d "%~dp0"
powershell -NoProfile -File screen.ps1 350 1 210,213,214,215 01-easy,02-medium,03-hard,04-random || exit /b 1
exit /b 0
