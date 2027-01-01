@echo off
cd /d "%~dp0"
powershell -NoProfile -File check.ps1 333
exit /b %errorlevel%
