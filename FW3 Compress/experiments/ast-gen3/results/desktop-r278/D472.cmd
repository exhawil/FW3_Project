@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D472 || exit /b 1
for %%w in (20 1) do (
 maps.exe "images" %%w 4 0124 FW3Ast.dll >ResultsGen3D472\images-%%w.csv 2>err.txt || exit /b 2
 echo images %%w OK
)
exit /b 0
