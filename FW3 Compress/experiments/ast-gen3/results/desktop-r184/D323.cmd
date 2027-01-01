@echo off
cd /d "%~dp0"
powershell -NoProfile -File pairs.ps1 323 2 148,192 02-medium,03-hard,01-easy,04-random
exit /b %errorlevel%
