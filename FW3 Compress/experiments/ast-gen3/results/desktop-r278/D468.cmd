@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D468 || exit /b 1
for %%w in (20) do (
 pixels.exe "images" %%w 6 012345 FW3Ast.dll >ResultsGen3D468\images-%%w.csv 2>err.txt || exit /b 2
 echo images %%w OK
)
exit /b 0
