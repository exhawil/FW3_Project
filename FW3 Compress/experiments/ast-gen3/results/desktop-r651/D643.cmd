@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D643 || exit /b 1
chain.exe >ResultsGen3D643\check.csv 2>err.txt || exit /b 2
exit /b 0
