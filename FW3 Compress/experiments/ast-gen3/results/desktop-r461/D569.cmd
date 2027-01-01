@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D569 || exit /b 1
for %%w in (20) do (
 hybrid.exe "holdout" %%w 6 012345 FW3Ast.dll >ResultsGen3D569\holdout-%%w.csv 2>err.txt || exit /b 2
 echo holdout %%w OK
)
for %%w in (20) do (
 hybrid.exe "images" %%w 6 012345 FW3Ast.dll >ResultsGen3D569\images-%%w.csv 2>err.txt || exit /b 2
 echo images %%w OK
)
for %%w in (20) do (
 hybrid.exe "raster" %%w 6 012345 FW3Ast.dll >ResultsGen3D569\raster-%%w.csv 2>err.txt || exit /b 2
 echo raster %%w OK
)
exit /b 0
