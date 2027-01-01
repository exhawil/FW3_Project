@echo off
cd /d "%~dp0"
powershell -NoProfile -File standard.ps1 438 2 254,257 01-easy,02-medium,03-hard,04-random || exit /b 1
exit /b 0
