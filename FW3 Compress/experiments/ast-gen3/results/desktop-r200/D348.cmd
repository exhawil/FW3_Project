@echo off
cd /d "%~dp0"
powershell -NoProfile -File trace.ps1 348 2 199,210 01-easy,03-hard || exit /b 1
exit /b 0
