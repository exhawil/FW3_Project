@echo off
cd /d "%~dp0"
powershell -NoProfile -File reverse.ps1 417 2 254,219 || exit /b 1
exit /b 0
