@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D579 || exit /b 1
for %%w in (20) do (
 paired.exe "original" %%w 6 10 FW3Ast.dll >ResultsGen3D579\original-%%w.csv 2>err.txt || exit /b 2
 echo original %%w OK
)
for %%w in (20) do (
 paired.exe "programs" %%w 6 10 FW3Ast.dll >ResultsGen3D579\programs-%%w.csv 2>err.txt || exit /b 2
 echo programs %%w OK
)
for %%w in (20) do (
 paired.exe "fonts" %%w 6 10 FW3Ast.dll >ResultsGen3D579\fonts-%%w.csv 2>err.txt || exit /b 2
 echo fonts %%w OK
)
for %%w in (20) do (
 paired.exe "images" %%w 6 10 FW3Ast.dll >ResultsGen3D579\images-%%w.csv 2>err.txt || exit /b 2
 echo images %%w OK
)
for %%w in (20) do (
 paired.exe "holdout" %%w 6 10 FW3Ast.dll >ResultsGen3D579\holdout-%%w.csv 2>err.txt || exit /b 2
 echo holdout %%w OK
)
exit /b 0
