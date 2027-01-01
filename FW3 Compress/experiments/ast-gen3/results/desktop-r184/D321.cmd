@echo off
cd /d "%~dp0"
powershell -NoProfile -File measure-run.ps1 321
exit /b %errorlevel%
