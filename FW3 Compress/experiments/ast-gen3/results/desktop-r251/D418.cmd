@echo off
cd /d "%~dp0"
powershell -NoProfile -File writes.ps1 418 2 219,254 03-hard,04-random || exit /b 1
exit /b 0
