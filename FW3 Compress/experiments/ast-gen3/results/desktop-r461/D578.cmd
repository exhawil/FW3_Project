@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D578 || exit /b 1
for %%w in (1) do (
 compact.exe "original" %%w 2 01 FW3Ast.dll >ResultsGen3D578\original-%%w.csv 2>err.txt || exit /b 2
 echo original %%w OK
)
for %%w in (1) do (
 compact.exe "holdout" %%w 2 01 FW3Ast.dll >ResultsGen3D578\holdout-%%w.csv 2>err.txt || exit /b 2
 echo holdout %%w OK
)
exit /b 0
