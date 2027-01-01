@echo off
cd /d "%~dp0"
powershell -NoProfile -File writes.ps1 442 1 259 || exit /b 1
exit /b 0
