@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D282 || exit /b 1
check146.exe >ResultsGen3D282\check.txt 2>err.txt || exit /b 2
type ResultsGen3D282\check.txt
