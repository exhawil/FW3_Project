@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D674 || exit /b 1
guard.exe >ResultsGen3D674\guard.csv 2>err.txt || exit /b 2
chain.exe >ResultsGen3D674\chain.csv 2>err.txt || exit /b 2
exit /b 0
