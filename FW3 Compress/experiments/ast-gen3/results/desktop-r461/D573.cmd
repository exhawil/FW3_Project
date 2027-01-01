@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D573 || exit /b 1
for %%w in (20) do (
 bias.exe "holdout" %%w 12 03214 FW3Ast.dll >ResultsGen3D573\holdout-%%w.csv 2>err.txt || exit /b 2
 echo holdout %%w OK
)
for %%w in (20) do (
 bias.exe "images" %%w 12 03214 FW3Ast.dll >ResultsGen3D573\images-%%w.csv 2>err.txt || exit /b 2
 echo images %%w OK
)
for %%w in (20) do (
 bias.exe "raster" %%w 12 03214 FW3Ast.dll >ResultsGen3D573\raster-%%w.csv 2>err.txt || exit /b 2
 echo raster %%w OK
)
exit /b 0
