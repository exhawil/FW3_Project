@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D583 || exit /b 1
for %%w in (20) do (
 gate.exe "holdout" %%w 1 0123456789 FW3Ast.dll >ResultsGen3D583\holdout-%%w.csv 2>err.txt || exit /b 2
 echo holdout %%w OK
)
for %%w in (20) do (
 gate.exe "raster" %%w 1 0123456789 FW3Ast.dll >ResultsGen3D583\raster-%%w.csv 2>err.txt || exit /b 2
 echo raster %%w OK
)
for %%w in (20) do (
 gate.exe "walk" %%w 1 0123456789 FW3Ast.dll >ResultsGen3D583\walk-%%w.csv 2>err.txt || exit /b 2
 echo walk %%w OK
)
for %%w in (20) do (
 gate.exe "audio" %%w 1 0123456789 FW3Ast.dll >ResultsGen3D583\audio-%%w.csv 2>err.txt || exit /b 2
 echo audio %%w OK
)
for %%w in (20) do (
 gate.exe "random32" %%w 1 0123456789 FW3Ast.dll >ResultsGen3D583\random32-%%w.csv 2>err.txt || exit /b 2
 echo random32 %%w OK
)
for %%w in (20) do (
 gate.exe "index" %%w 1 0123456789 FW3Ast.dll >ResultsGen3D583\index-%%w.csv 2>err.txt || exit /b 2
 echo index %%w OK
)
for %%w in (20) do (
 gate.exe "images" %%w 1 0123456789 FW3Ast.dll >ResultsGen3D583\images-%%w.csv 2>err.txt || exit /b 2
 echo images %%w OK
)
exit /b 0
