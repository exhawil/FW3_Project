@echo off
cd /d "%~dp0"
powershell -NoProfile -File run.ps1 299
exit /b %errorlevel%
