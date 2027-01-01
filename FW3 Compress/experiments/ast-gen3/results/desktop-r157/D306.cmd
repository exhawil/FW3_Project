@echo off
cd /d "%~dp0"
powershell -NoProfile -File pairs.ps1 306 2 169,148 03-hard,04-random,01-easy,02-medium
exit /b %errorlevel%
