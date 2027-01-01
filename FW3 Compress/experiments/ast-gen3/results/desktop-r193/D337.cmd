@echo off
cd /d "%~dp0"
powershell -NoProfile -File check.ps1 337 || exit /b 1
powershell -NoProfile -File boundary.ps1 337 || exit /b 2
