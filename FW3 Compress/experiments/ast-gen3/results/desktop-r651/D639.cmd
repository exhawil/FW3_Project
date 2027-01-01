@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D639 || exit /b 1
guard.exe >ResultsGen3D639\check.csv 2>err.txt || exit /b 2
exit /b 0
