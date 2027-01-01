@echo off
cd /d "%~dp0"
powershell -NoProfile -File test.ps1 308 1 170,174,175,176 02-medium,03-hard,01-easy,04-random
exit /b %errorlevel%
