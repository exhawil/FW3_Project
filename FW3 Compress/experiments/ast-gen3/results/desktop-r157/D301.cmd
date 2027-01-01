@echo off
cd /d "%~dp0"
powershell -NoProfile -File test.ps1 301
exit /b %errorlevel%
