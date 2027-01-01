@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D582 || exit /b 1
for %%w in (20) do (
 planes.exe "images" %%w 7 0123456 FW3Ast.dll >ResultsGen3D582\images-%%w.csv 2>err.txt || exit /b 2
 echo images %%w OK
)
for %%w in (20) do (
 planes.exe "holdout" %%w 7 0123456 FW3Ast.dll >ResultsGen3D582\holdout-%%w.csv 2>err.txt || exit /b 2
 echo holdout %%w OK
)
for %%w in (20) do (
 planes.exe "raster" %%w 7 0123456 FW3Ast.dll >ResultsGen3D582\raster-%%w.csv 2>err.txt || exit /b 2
 echo raster %%w OK
)
for %%w in (20) do (
 planes.exe "gray" %%w 7 0123456 FW3Ast.dll >ResultsGen3D582\gray-%%w.csv 2>err.txt || exit /b 2
 echo gray %%w OK
)
for %%w in (20) do (
 planes.exe "sprite" %%w 7 0123456 FW3Ast.dll >ResultsGen3D582\sprite-%%w.csv 2>err.txt || exit /b 2
 echo sprite %%w OK
)
for %%w in (20) do (
 planes.exe "sparse" %%w 7 0123456 FW3Ast.dll >ResultsGen3D582\sparse-%%w.csv 2>err.txt || exit /b 2
 echo sparse %%w OK
)
exit /b 0
