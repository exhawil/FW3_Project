@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D713 || exit /b 1
verify.exe >ResultsGen3D713\serial.csv 2>err.txt || exit /b 2
verify.exe parallel >ResultsGen3D713\valid.csv 2>>err.txt || exit /b 3
exit /b 0
