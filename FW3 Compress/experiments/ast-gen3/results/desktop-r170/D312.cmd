@echo off
cd /d "%~dp0"
mkdir ResultsGen3D312 || exit /b 1
powershell -NoProfile -File independent.ps1 ResultsGen3D312 || exit /b 4
