@echo off
cd /d "%~dp0"
powershell -NoProfile -File mixed.ps1 425 2 255,254 all || exit /b 1
exit /b 0
