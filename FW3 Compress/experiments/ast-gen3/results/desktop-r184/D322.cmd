@echo off
cd /d "%~dp0"
powershell -NoProfile -File measure-run.ps1 322 1 188,189,190,191 01-easy,02-medium,04-random,03-hard
exit /b %errorlevel%
