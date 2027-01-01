@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D629 || exit /b 1
valid.exe >ResultsGen3D629\check.csv 2>err.txt || exit /b 2
exit /b 0
