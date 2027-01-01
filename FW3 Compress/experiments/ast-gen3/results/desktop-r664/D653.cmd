@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D653 || exit /b 1
chain.exe >ResultsGen3D653\check.csv 2>err.txt || exit /b 2
exit /b 0
