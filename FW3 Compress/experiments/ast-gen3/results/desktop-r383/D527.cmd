@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D527 || exit /b 1
for %%w in (20) do (
 relax.exe "inf" %%w 7 0123456 FW3Ast.dll >ResultsGen3D527\inf-%%w.csv 2>err.txt || exit /b 2
 echo inf %%w OK
)
for %%w in (20) do (
 relax.exe "wide" %%w 7 0123456 FW3Ast.dll >ResultsGen3D527\wide-%%w.csv 2>err.txt || exit /b 2
 echo wide %%w OK
)
for %%w in (20) do (
 relax.exe "mof" %%w 7 0123456 FW3Ast.dll >ResultsGen3D527\mof-%%w.csv 2>err.txt || exit /b 2
 echo mof %%w OK
)
for %%w in (20) do (
 relax.exe "original" %%w 7 0123456 FW3Ast.dll >ResultsGen3D527\original-%%w.csv 2>err.txt || exit /b 2
 echo original %%w OK
)
for %%w in (20) do (
 relax.exe "libraries" %%w 7 0123456 FW3Ast.dll >ResultsGen3D527\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
exit /b 0
