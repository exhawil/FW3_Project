@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D521 || exit /b 1
guard.exe >ResultsGen3D521\check.csv 2>err.txt || exit /b 2
exit /b 0
