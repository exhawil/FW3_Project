@echo off
cd /d "%~dp0"
powershell -NoProfile -File windows.ps1 327 4 148,192
exit /b %errorlevel%
