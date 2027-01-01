@echo off
cd /d "%~dp0"
powershell -NoProfile -File age.ps1 349 2 0,250,2000 01-easy,03-hard || exit /b 1
exit /b 0
