@echo off
cd /d "%~dp0"
powershell -NoProfile -File screen-run.ps1 328
exit /b %errorlevel%
