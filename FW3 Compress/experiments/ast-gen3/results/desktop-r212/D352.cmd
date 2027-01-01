@echo off
cd /d "%~dp0"
powershell -NoProfile -File speed.ps1 352 1 210,216,217,218 02-medium,01-easy,04-random,03-hard || exit /b 1
exit /b 0
