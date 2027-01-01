@echo off
cd /d "%~dp0"
powershell -NoProfile -File safety.ps1 331
exit /b %errorlevel%
