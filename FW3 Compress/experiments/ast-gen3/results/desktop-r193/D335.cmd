@echo off
cd /d "%~dp0"
powershell -NoProfile -File windows.ps1 335 4 192,199
exit /b %errorlevel%
