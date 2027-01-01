@echo off
cd /d "%~dp0"
powershell -NoProfile -File race.ps1 341 1 199,204,205,206 01-easy,02-medium,03-hard,04-random || exit /b 1
exit /b 0
