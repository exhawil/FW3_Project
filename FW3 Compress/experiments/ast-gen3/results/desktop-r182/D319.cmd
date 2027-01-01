@echo off
cd /d "%~dp0"
mkdir ResultsGen3D319 || exit /b 1
powershell -NoProfile -File safety.ps1 ResultsGen3D319 183 || exit /b 2
powershell -NoProfile -File edges.ps1 ResultsGen3D319 || exit /b 3
powershell -NoProfile -File second.ps1 ResultsGen3D319 || exit /b 4
