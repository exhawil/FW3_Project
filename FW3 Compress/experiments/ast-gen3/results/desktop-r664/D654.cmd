@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D654 || exit /b 1
stress.exe >ResultsGen3D654\check.csv 2>err.txt || exit /b 2
exit /b 0
