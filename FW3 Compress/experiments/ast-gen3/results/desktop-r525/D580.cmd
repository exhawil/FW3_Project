@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D580 || exit /b 1
for %%w in (20) do (
 survey.exe "images" %%w 1 0 FW3Ast.dll >ResultsGen3D580\images-%%w.csv 2>err.txt || exit /b 2
 echo images %%w OK
)
for %%w in (20) do (
 survey.exe "holdout" %%w 1 0 FW3Ast.dll >ResultsGen3D580\holdout-%%w.csv 2>err.txt || exit /b 2
 echo holdout %%w OK
)
for %%w in (20) do (
 survey.exe "raster" %%w 1 0 FW3Ast.dll >ResultsGen3D580\raster-%%w.csv 2>err.txt || exit /b 2
 echo raster %%w OK
)
exit /b 0
