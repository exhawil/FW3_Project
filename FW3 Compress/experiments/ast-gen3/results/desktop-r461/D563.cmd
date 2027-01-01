@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D563 || exit /b 1
for %%w in (20) do (
 tri.exe "original" %%w 5 01234567 FW3Ast.dll >ResultsGen3D563\original-%%w.csv 2>err.txt || exit /b 2
 echo original %%w OK
)
for %%w in (20) do (
 tri.exe "programs" %%w 5 01234567 FW3Ast.dll >ResultsGen3D563\programs-%%w.csv 2>err.txt || exit /b 2
 echo programs %%w OK
)
for %%w in (20) do (
 tri.exe "fonts" %%w 5 01234567 FW3Ast.dll >ResultsGen3D563\fonts-%%w.csv 2>err.txt || exit /b 2
 echo fonts %%w OK
)
for %%w in (20) do (
 tri.exe "images" %%w 5 01234567 FW3Ast.dll >ResultsGen3D563\images-%%w.csv 2>err.txt || exit /b 2
 echo images %%w OK
)
for %%w in (20) do (
 tri.exe "holdout" %%w 5 01234567 FW3Ast.dll >ResultsGen3D563\holdout-%%w.csv 2>err.txt || exit /b 2
 echo holdout %%w OK
)
exit /b 0
