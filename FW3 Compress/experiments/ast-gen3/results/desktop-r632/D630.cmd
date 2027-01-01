@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D630 || exit /b 1
bounds.exe >ResultsGen3D630\check.csv 2>err.txt || exit /b 2
exit /b 0
