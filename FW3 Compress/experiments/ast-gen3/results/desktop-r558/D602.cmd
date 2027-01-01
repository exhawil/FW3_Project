@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D602 || exit /b 1
check.exe >ResultsGen3D602\check.csv 2>err.txt || exit /b 2
exit /b 0
