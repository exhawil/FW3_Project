@echo off
cd /d "%~dp0"
powershell -NoProfile -File test.ps1 303 2 157,166,167,168 02-medium,04-random
exit /b %errorlevel%
