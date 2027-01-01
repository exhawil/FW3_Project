@echo off
cd /d "%~dp0"
powershell -NoProfile -File reverse.ps1 357 3 219,210 || exit /b 1
exit /b 0
