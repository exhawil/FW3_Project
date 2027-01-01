@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D627 || exit /b 1
debug.exe >ResultsGen3D627\check.csv 2>err.txt || exit /b 2
exit /b 0
