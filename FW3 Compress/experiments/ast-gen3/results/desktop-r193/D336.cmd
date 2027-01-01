@echo off
cd /d "%~dp0"
powershell -NoProfile -File budget-run.ps1 336 2 192,199 04-random,01-easy,03-hard,02-medium
exit /b %errorlevel%
