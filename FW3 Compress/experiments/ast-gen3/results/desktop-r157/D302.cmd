@echo off
cd /d "%~dp0"
powershell -NoProfile -File test.ps1 302 1 157,163,164,165 02-medium,04-random
exit /b %errorlevel%
