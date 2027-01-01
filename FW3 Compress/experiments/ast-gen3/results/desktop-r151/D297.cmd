@echo off
cd /d "%~dp0"
mkdir ResultsGen3D297 || exit /b 1
check.exe > ResultsGen3D297\check.txt 2>&1
type ResultsGen3D297\check.txt
findstr PASS ResultsGen3D297\check.txt >nul || exit /b 2
