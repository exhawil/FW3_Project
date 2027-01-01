@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D589 || exit /b 1
guard.exe >ResultsGen3D589\check.csv 2>err.txt || exit /b 2
exit /b 0
