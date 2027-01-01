@echo off
cd /d "%~dp0"
powershell -NoProfile -File pairs.ps1 326 2 192,148 04-random,01-easy,03-hard,02-medium
exit /b %errorlevel%
