@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D581 || exit /b 1
for %%w in (20) do (
 split.exe "images" %%w 5 01234 FW3Ast.dll >ResultsGen3D581\images-%%w.csv 2>err.txt || exit /b 2
 echo images %%w OK
)
for %%w in (20) do (
 split.exe "holdout" %%w 5 01234 FW3Ast.dll >ResultsGen3D581\holdout-%%w.csv 2>err.txt || exit /b 2
 echo holdout %%w OK
)
for %%w in (20) do (
 split.exe "raster" %%w 5 01234 FW3Ast.dll >ResultsGen3D581\raster-%%w.csv 2>err.txt || exit /b 2
 echo raster %%w OK
)
exit /b 0
