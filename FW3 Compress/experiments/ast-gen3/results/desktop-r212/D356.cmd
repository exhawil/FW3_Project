@echo off
cd /d "%~dp0"
powershell -NoProfile -File layout.ps1 356 3 210,219 || exit /b 1
exit /b 0
