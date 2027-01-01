@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D586 || exit /b 1
for %%w in (20) do (
 quart.exe "steps" %%w 6 021 FW3Ast.dll >ResultsGen3D586\steps-%%w.csv 2>err.txt || exit /b 2
 echo steps %%w OK
)
for %%w in (20) do (
 quart.exe "walk" %%w 6 021 FW3Ast.dll >ResultsGen3D586\walk-%%w.csv 2>err.txt || exit /b 2
 echo walk %%w OK
)
for %%w in (20) do (
 quart.exe "slopes" %%w 6 021 FW3Ast.dll >ResultsGen3D586\slopes-%%w.csv 2>err.txt || exit /b 2
 echo slopes %%w OK
)
for %%w in (20) do (
 quart.exe "near" %%w 6 021 FW3Ast.dll >ResultsGen3D586\near-%%w.csv 2>err.txt || exit /b 2
 echo near %%w OK
)
for %%w in (20) do (
 quart.exe "raster" %%w 6 021 FW3Ast.dll >ResultsGen3D586\raster-%%w.csv 2>err.txt || exit /b 2
 echo raster %%w OK
)
for %%w in (20) do (
 quart.exe "holdout" %%w 6 021 FW3Ast.dll >ResultsGen3D586\holdout-%%w.csv 2>err.txt || exit /b 2
 echo holdout %%w OK
)
exit /b 0
