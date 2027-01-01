@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D285 || exit /b 1
for %%A in (147 146) do (
 mix%%A.exe >ResultsGen3D285\mix%%A.txt 2>>err.txt || exit /b 2
 type ResultsGen3D285\mix%%A.txt
)
