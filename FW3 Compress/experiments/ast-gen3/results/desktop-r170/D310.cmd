@echo off
cd /d "%~dp0"
powershell -NoProfile -File pairs.ps1 310 2 169,180 02-medium,03-hard,04-random,01-easy
exit /b %errorlevel%
