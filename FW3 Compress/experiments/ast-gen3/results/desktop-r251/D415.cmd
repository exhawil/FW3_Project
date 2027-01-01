@echo off
cd /d "%~dp0"
powershell -NoProfile -File writes.ps1 415 1 254 || exit /b 1
exit /b 0
