@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D469 || exit /b 1
for %%w in (20) do (
 diagnose.exe "images" %%w 1 10 FW3Ast.dll >ResultsGen3D469\images-%%w.csv 2>err.txt || exit /b 2
 echo images %%w OK
)
exit /b 0
