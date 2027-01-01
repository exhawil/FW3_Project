@echo off
cd /d "%~dp0"
powershell -NoProfile -File watch.ps1 317 2 169,183 04-random,03-hard,02-medium,01-easy
exit /b %errorlevel%
