@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D574 || exit /b 1
for %%w in (20 8) do (
 compact.exe "legacy32" %%w 8 10 FW3Ast.dll >ResultsGen3D574\legacy32-%%w.csv 2>err.txt || exit /b 2
 echo legacy32 %%w OK
)
for %%w in (20 8) do (
 compact.exe "components" %%w 8 10 FW3Ast.dll >ResultsGen3D574\components-%%w.csv 2>err.txt || exit /b 2
 echo components %%w OK
)
for %%w in (20 8) do (
 compact.exe "raster" %%w 8 10 FW3Ast.dll >ResultsGen3D574\raster-%%w.csv 2>err.txt || exit /b 2
 echo raster %%w OK
)
for %%w in (20 8) do (
 compact.exe "images" %%w 8 10 FW3Ast.dll >ResultsGen3D574\images-%%w.csv 2>err.txt || exit /b 2
 echo images %%w OK
)
for %%w in (20 8) do (
 compact.exe "holdout" %%w 8 10 FW3Ast.dll >ResultsGen3D574\holdout-%%w.csv 2>err.txt || exit /b 2
 echo holdout %%w OK
)
for %%w in (20 8) do (
 compact.exe "fonts" %%w 8 10 FW3Ast.dll >ResultsGen3D574\fonts-%%w.csv 2>err.txt || exit /b 2
 echo fonts %%w OK
)
for %%w in (20 8) do (
 compact.exe "programs" %%w 8 10 FW3Ast.dll >ResultsGen3D574\programs-%%w.csv 2>err.txt || exit /b 2
 echo programs %%w OK
)
for %%w in (20 8) do (
 compact.exe "original" %%w 8 10 FW3Ast.dll >ResultsGen3D574\original-%%w.csv 2>err.txt || exit /b 2
 echo original %%w OK
)
exit /b 0
