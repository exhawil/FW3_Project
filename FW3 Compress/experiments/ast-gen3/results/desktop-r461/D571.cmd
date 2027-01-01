@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D571 || exit /b 1
for %%w in (20) do (
 compact.exe "original" %%w 8 01 FW3Ast.dll >ResultsGen3D571\original-%%w.csv 2>err.txt || exit /b 2
 echo original %%w OK
)
for %%w in (20) do (
 compact.exe "programs" %%w 8 01 FW3Ast.dll >ResultsGen3D571\programs-%%w.csv 2>err.txt || exit /b 2
 echo programs %%w OK
)
for %%w in (20) do (
 compact.exe "fonts" %%w 8 01 FW3Ast.dll >ResultsGen3D571\fonts-%%w.csv 2>err.txt || exit /b 2
 echo fonts %%w OK
)
for %%w in (20) do (
 compact.exe "holdout" %%w 8 01 FW3Ast.dll >ResultsGen3D571\holdout-%%w.csv 2>err.txt || exit /b 2
 echo holdout %%w OK
)
for %%w in (20) do (
 compact.exe "images" %%w 8 01 FW3Ast.dll >ResultsGen3D571\images-%%w.csv 2>err.txt || exit /b 2
 echo images %%w OK
)
for %%w in (20) do (
 compact.exe "raster" %%w 8 01 FW3Ast.dll >ResultsGen3D571\raster-%%w.csv 2>err.txt || exit /b 2
 echo raster %%w OK
)
for %%w in (20) do (
 compact.exe "components" %%w 8 01 FW3Ast.dll >ResultsGen3D571\components-%%w.csv 2>err.txt || exit /b 2
 echo components %%w OK
)
for %%w in (20) do (
 compact.exe "legacy32" %%w 8 01 FW3Ast.dll >ResultsGen3D571\legacy32-%%w.csv 2>err.txt || exit /b 2
 echo legacy32 %%w OK
)
for %%w in (20) do (
 compact.exe "locale" %%w 8 01 FW3Ast.dll >ResultsGen3D571\locale-%%w.csv 2>err.txt || exit /b 2
 echo locale %%w OK
)
exit /b 0
