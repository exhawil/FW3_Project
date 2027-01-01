@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D710 || exit /b 1
valid.exe >ResultsGen3D710\valid.csv 2>>err.txt || exit /b 3
exit /b 0
