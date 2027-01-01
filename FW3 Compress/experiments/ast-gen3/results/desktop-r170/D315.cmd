@echo off
cd /d "%~dp0"
powershell -NoProfile -File pairs.ps1 315 2 181,169 02-medium,03-hard,04-random,01-easy
exit /b %errorlevel%
