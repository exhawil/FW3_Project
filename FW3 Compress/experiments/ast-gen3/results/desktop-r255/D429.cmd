@echo off
cd /d "%~dp0"
powershell -NoProfile -File reverse.ps1 429 2 257,254 all || exit /b 1
exit /b 0
