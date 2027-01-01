@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D584 || exit /b 1
for %%w in (20) do (
 lift.exe "holdout" %%w 2 01234567 FW3Ast.dll >ResultsGen3D584\holdout-%%w.csv 2>err.txt || exit /b 2
 echo holdout %%w OK
)
for %%w in (20) do (
 lift.exe "images" %%w 2 01234567 FW3Ast.dll >ResultsGen3D584\images-%%w.csv 2>err.txt || exit /b 2
 echo images %%w OK
)
for %%w in (20) do (
 lift.exe "raster" %%w 2 01234567 FW3Ast.dll >ResultsGen3D584\raster-%%w.csv 2>err.txt || exit /b 2
 echo raster %%w OK
)
for %%w in (20) do (
 lift.exe "walk" %%w 2 01234567 FW3Ast.dll >ResultsGen3D584\walk-%%w.csv 2>err.txt || exit /b 2
 echo walk %%w OK
)
for %%w in (20) do (
 lift.exe "audio" %%w 2 01234567 FW3Ast.dll >ResultsGen3D584\audio-%%w.csv 2>err.txt || exit /b 2
 echo audio %%w OK
)
for %%w in (20) do (
 lift.exe "random32" %%w 2 01234567 FW3Ast.dll >ResultsGen3D584\random32-%%w.csv 2>err.txt || exit /b 2
 echo random32 %%w OK
)
for %%w in (20) do (
 lift.exe "index" %%w 2 01234567 FW3Ast.dll >ResultsGen3D584\index-%%w.csv 2>err.txt || exit /b 2
 echo index %%w OK
)
for %%w in (20) do (
 lift.exe "gray" %%w 2 01234567 FW3Ast.dll >ResultsGen3D584\gray-%%w.csv 2>err.txt || exit /b 2
 echo gray %%w OK
)
for %%w in (20) do (
 lift.exe "sprite" %%w 2 01234567 FW3Ast.dll >ResultsGen3D584\sprite-%%w.csv 2>err.txt || exit /b 2
 echo sprite %%w OK
)
for %%w in (20) do (
 lift.exe "sparse" %%w 2 01234567 FW3Ast.dll >ResultsGen3D584\sparse-%%w.csv 2>err.txt || exit /b 2
 echo sparse %%w OK
)
exit /b 0
