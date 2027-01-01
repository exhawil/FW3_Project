@echo off
cd /d "%~dp0"
powershell -NoProfile -File pairs.ps1 313 2 181,169 01-easy,04-random,03-hard,02-medium
exit /b %errorlevel%
