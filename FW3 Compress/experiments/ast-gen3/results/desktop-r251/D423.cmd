@echo off
cd /d "%~dp0"
powershell -NoProfile -File retry.ps1 423  || exit /b 1
exit /b 0
