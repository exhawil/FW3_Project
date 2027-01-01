@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D473 || exit /b 1
for %%w in (20 1) do (
 maps.exe "holdout" %%w 8 20 FW3Ast.dll >ResultsGen3D473\holdout-%%w.csv 2>err.txt || exit /b 2
 echo holdout %%w OK
)
for %%w in (20 1) do (
 maps.exe "images" %%w 8 20 FW3Ast.dll >ResultsGen3D473\images-%%w.csv 2>err.txt || exit /b 2
 echo images %%w OK
)
exit /b 0
