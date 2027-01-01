@echo off
cd /d "%~dp0"
powershell -NoProfile -File pairs.ps1 353 2 210,219 01-easy,02-medium,03-hard,04-random || exit /b 1
exit /b 0
