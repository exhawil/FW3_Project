@echo off
cd /d "%~dp0"
powershell -NoProfile -File repack.ps1 320
exit /b %errorlevel%
