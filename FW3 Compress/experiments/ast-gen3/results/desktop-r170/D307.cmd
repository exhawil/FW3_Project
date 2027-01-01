@echo off
cd /d "%~dp0"
powershell -NoProfile -File test.ps1 307 1 170,171,172,173 01-easy,02-medium,03-hard,04-random
exit /b %errorlevel%
