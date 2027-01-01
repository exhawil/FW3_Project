@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D471 || exit /b 1
for %%w in (1) do (
 trio.exe "images" %%w 3 04 FW3Ast.dll >ResultsGen3D471\images-%%w.csv 2>err.txt || exit /b 2
 echo images %%w OK
)
exit /b 0
