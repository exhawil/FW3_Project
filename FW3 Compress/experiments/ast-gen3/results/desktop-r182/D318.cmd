@echo off
cd /d "%~dp0"
powershell -NoProfile -File rotate.ps1 318 3 169,181,183 02-medium,04-random,01-easy,03-hard
exit /b %errorlevel%
