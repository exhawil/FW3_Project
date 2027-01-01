@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D568 || exit /b 1
for %%w in (20) do (
 smooth.exe "images" %%w 7 0123456 FW3Ast.dll >ResultsGen3D568\images-%%w.csv 2>err.txt || exit /b 2
 echo images %%w OK
)
for %%w in (20) do (
 smooth.exe "holdout" %%w 7 0123456 FW3Ast.dll >ResultsGen3D568\holdout-%%w.csv 2>err.txt || exit /b 2
 echo holdout %%w OK
)
for %%w in (20) do (
 smooth.exe "programs" %%w 7 0123456 FW3Ast.dll >ResultsGen3D568\programs-%%w.csv 2>err.txt || exit /b 2
 echo programs %%w OK
)
for %%w in (20) do (
 smooth.exe "fonts" %%w 7 0123456 FW3Ast.dll >ResultsGen3D568\fonts-%%w.csv 2>err.txt || exit /b 2
 echo fonts %%w OK
)
for %%w in (20) do (
 smooth.exe "original" %%w 7 0123456 FW3Ast.dll >ResultsGen3D568\original-%%w.csv 2>err.txt || exit /b 2
 echo original %%w OK
)
exit /b 0
