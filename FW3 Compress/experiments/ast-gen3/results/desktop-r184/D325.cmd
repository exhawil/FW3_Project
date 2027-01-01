@echo off
cd /d "%~dp0"
powershell -NoProfile -File check.ps1 325
exit /b %errorlevel%
