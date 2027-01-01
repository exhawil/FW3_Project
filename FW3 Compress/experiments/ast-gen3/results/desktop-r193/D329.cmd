@echo off
cd /d "%~dp0"
powershell -NoProfile -File screen-run.ps1 329 1 196,197,192 02-medium,04-random,01-easy,03-hard
exit /b %errorlevel%
