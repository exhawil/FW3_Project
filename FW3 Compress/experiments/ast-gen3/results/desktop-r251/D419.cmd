@echo off
cd /d "%~dp0"
powershell -NoProfile -File mixed.ps1 419 2 219,254 all || exit /b 1
exit /b 0
