@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D706 || exit /b 1
bound.exe >ResultsGen3D706\bounds.csv 2>err.txt || exit /b 2
valid.exe >ResultsGen3D706\valid.csv 2>>err.txt || exit /b 3
exit /b 0
