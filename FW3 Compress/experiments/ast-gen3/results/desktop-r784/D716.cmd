@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D716 || exit /b 1
micro.exe >ResultsGen3D716\valid.csv 2>>err.txt || exit /b 3
exit /b 0
