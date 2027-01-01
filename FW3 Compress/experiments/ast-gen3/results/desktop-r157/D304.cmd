@echo off
cd /d "%~dp0"
powershell -NoProfile -File pairs.ps1 304 2 148,169 01-easy,02-medium,03-hard,04-random
exit /b %errorlevel%
