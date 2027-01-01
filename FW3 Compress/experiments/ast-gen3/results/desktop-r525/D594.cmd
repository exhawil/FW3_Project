@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D594 || exit /b 1
edges.exe >ResultsGen3D594\check.csv 2>err.txt || exit /b 2
exit /b 0
