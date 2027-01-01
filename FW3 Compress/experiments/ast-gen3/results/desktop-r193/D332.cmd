@echo off
cd /d "%~dp0"
powershell -NoProfile -File pairs.ps1 332 2 198,192 02-medium,04-random,01-easy,03-hard
exit /b %errorlevel%
