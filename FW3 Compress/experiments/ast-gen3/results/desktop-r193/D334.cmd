@echo off
cd /d "%~dp0"
powershell -NoProfile -File windows.ps1 334 4 192,198
exit /b %errorlevel%
