@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D587 || exit /b 1
for %%w in (20) do (
 triples.exe "near" %%w 4 023 FW3Ast.dll >ResultsGen3D587\near-%%w.csv 2>err.txt || exit /b 2
 echo near %%w OK
)
for %%w in (20) do (
 triples.exe "steps" %%w 4 023 FW3Ast.dll >ResultsGen3D587\steps-%%w.csv 2>err.txt || exit /b 2
 echo steps %%w OK
)
for %%w in (20) do (
 triples.exe "walk" %%w 4 023 FW3Ast.dll >ResultsGen3D587\walk-%%w.csv 2>err.txt || exit /b 2
 echo walk %%w OK
)
for %%w in (20) do (
 triples.exe "slopes" %%w 4 023 FW3Ast.dll >ResultsGen3D587\slopes-%%w.csv 2>err.txt || exit /b 2
 echo slopes %%w OK
)
for %%w in (20) do (
 triples.exe "raster" %%w 4 023 FW3Ast.dll >ResultsGen3D587\raster-%%w.csv 2>err.txt || exit /b 2
 echo raster %%w OK
)
for %%w in (20) do (
 triples.exe "images" %%w 4 023 FW3Ast.dll >ResultsGen3D587\images-%%w.csv 2>err.txt || exit /b 2
 echo images %%w OK
)
for %%w in (20) do (
 triples.exe "holdout" %%w 4 023 FW3Ast.dll >ResultsGen3D587\holdout-%%w.csv 2>err.txt || exit /b 2
 echo holdout %%w OK
)
exit /b 0
