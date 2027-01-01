@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D510 || exit /b 1
safe.exe >ResultsGen3D510\check.csv 2>err.txt || exit /b 2
exit /b 0
