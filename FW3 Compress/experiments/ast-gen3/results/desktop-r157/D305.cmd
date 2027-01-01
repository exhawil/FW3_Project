@echo off
cd /d "%~dp0"
mkdir ResultsGen3D305 || exit /b 1
powershell -NoProfile -File safety.ps1 ResultsGen3D305 169 || exit /b 2
powershell -NoProfile -File edge.ps1 ResultsGen3D305 || exit /b 3
