@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D497 || exit /b 1
for %%w in (20) do (
 sweep.exe "inf" %%w 10 0123456789 FW3Ast.dll >ResultsGen3D497\inf-%%w.csv 2>err.txt || exit /b 2
 echo inf %%w OK
)
for %%w in (20) do (
 sweep.exe "wide" %%w 10 0123456789 FW3Ast.dll >ResultsGen3D497\wide-%%w.csv 2>err.txt || exit /b 2
 echo wide %%w OK
)
for %%w in (20) do (
 sweep.exe "mof" %%w 10 0123456789 FW3Ast.dll >ResultsGen3D497\mof-%%w.csv 2>err.txt || exit /b 2
 echo mof %%w OK
)
exit /b 0
