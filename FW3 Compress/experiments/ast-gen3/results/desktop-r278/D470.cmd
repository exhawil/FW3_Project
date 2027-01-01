@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D470 || exit /b 1
for %%w in (20) do (
 trio.exe "images" %%w 6 012345 FW3Ast.dll >ResultsGen3D470\images-%%w.csv 2>err.txt || exit /b 2
 echo images %%w OK
)
exit /b 0
