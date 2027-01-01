@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D588 || exit /b 1
for %%w in (20 1) do (
 chosen.exe "middle" %%w 8 01 FW3Ast.dll >ResultsGen3D588\middle-%%w.csv 2>err.txt || exit /b 2
 echo middle %%w OK
)
for %%w in (20 1) do (
 chosen.exe "images" %%w 8 01 FW3Ast.dll >ResultsGen3D588\images-%%w.csv 2>err.txt || exit /b 2
 echo images %%w OK
)
for %%w in (20 1) do (
 chosen.exe "holdout" %%w 8 01 FW3Ast.dll >ResultsGen3D588\holdout-%%w.csv 2>err.txt || exit /b 2
 echo holdout %%w OK
)
for %%w in (20 1) do (
 chosen.exe "raster" %%w 8 01 FW3Ast.dll >ResultsGen3D588\raster-%%w.csv 2>err.txt || exit /b 2
 echo raster %%w OK
)
exit /b 0
