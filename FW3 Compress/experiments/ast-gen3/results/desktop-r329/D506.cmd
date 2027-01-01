@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D506 || exit /b 1
safety.exe >ResultsGen3D506\check.csv 2>err.txt || exit /b 2
exit /b 0
