@echo off
cd /d "%~dp0"
mkdir ResultsGen3D311 || exit /b 1
powershell -NoProfile -File safety.ps1 ResultsGen3D311 180 || exit /b 2
powershell -NoProfile -File edge.ps1 ResultsGen3D311 || exit /b 3
powershell -NoProfile -File holdout.ps1 ResultsGen3D311 || exit /b 4
