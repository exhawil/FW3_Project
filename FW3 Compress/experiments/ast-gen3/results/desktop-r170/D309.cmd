@echo off
cd /d "%~dp0"
powershell -NoProfile -File test.ps1 309 1 170,177,178,179 01-easy,03-hard,02-medium,04-random
exit /b %errorlevel%
