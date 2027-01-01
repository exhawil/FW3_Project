@echo off
cd /d "%~dp0"
powershell -NoProfile -File oracle.ps1 424 2 219,253 all || exit /b 1
exit /b 0
