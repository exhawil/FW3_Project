@echo off
cd /d "%~dp0"
powershell -NoProfile -File safety.ps1 324
exit /b %errorlevel%
