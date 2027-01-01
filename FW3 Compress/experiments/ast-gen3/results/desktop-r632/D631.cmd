@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D631 || exit /b 1
all.exe >ResultsGen3D631\check.csv 2>err.txt || exit /b 2
exit /b 0
