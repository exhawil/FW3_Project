@echo off
cd /d "%~dp0"
powershell -NoProfile -File pairs.ps1 330 2 192,198 03-hard,01-easy,04-random,02-medium
exit /b %errorlevel%
