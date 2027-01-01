@echo off
cd /d "%~dp0"
powershell -NoProfile -File extra.ps1 300
exit /b %errorlevel%
