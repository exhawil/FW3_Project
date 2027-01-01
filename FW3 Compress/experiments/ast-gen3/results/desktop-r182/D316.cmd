@echo off
cd /d "%~dp0"
powershell -NoProfile -File first.ps1 316 2 169,181 01-easy,02-medium,03-hard,04-random
exit /b %errorlevel%
