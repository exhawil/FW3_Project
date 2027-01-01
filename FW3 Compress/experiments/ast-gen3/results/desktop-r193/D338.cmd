@echo off
cd /d "%~dp0"
powershell -NoProfile -File budget-run.ps1 338 2 199,192 02-medium,03-hard,01-easy,04-random
exit /b %errorlevel%
