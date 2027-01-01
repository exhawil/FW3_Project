@echo off
cd /d "%~dp0"
powershell -NoProfile -File writes.ps1 439 1 257 || exit /b 1
exit /b 0
