@echo off
cd /d "%~dp0"
powershell -NoProfile -File layout.ps1 416 2 219,254 || exit /b 1
exit /b 0
