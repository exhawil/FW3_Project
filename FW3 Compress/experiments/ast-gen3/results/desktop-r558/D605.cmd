@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D605 || exit /b 1
guard.exe >ResultsGen3D605\check.csv 2>err.txt || exit /b 2
exit /b 0
