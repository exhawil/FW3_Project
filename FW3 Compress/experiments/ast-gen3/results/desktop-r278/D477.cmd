@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D477 || exit /b 1
for %%w in (20 1) do (
 candidate.exe "middle" %%w 8 01 FW3Ast.dll >ResultsGen3D477\middle-%%w.csv 2>err.txt || exit /b 2
 echo middle %%w OK
)
for %%w in (20 1) do (
 candidate.exe "holdout" %%w 8 01 FW3Ast.dll >ResultsGen3D477\holdout-%%w.csv 2>err.txt || exit /b 2
 echo holdout %%w OK
)
for %%w in (20 1) do (
 candidate.exe "images" %%w 8 01 FW3Ast.dll >ResultsGen3D477\images-%%w.csv 2>err.txt || exit /b 2
 echo images %%w OK
)
exit /b 0
