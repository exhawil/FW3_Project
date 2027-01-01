@echo off
cd /d "%~dp0"
powershell -NoProfile -File mixed.ps1 433 2 254,257 all || exit /b 1
exit /b 0
