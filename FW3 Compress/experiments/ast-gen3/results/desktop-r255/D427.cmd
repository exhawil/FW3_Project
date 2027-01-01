@echo off
cd /d "%~dp0"
powershell -NoProfile -File mixed.ps1 427 2 254,256 all || exit /b 1
exit /b 0
