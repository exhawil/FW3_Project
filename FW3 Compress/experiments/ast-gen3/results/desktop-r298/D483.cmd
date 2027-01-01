@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D483 || exit /b 1
for %%w in (20 1) do (
 slab.exe "wide" %%w 5 01234 FW3Ast.dll >ResultsGen3D483\wide-%%w.csv 2>err.txt || exit /b 2
 echo wide %%w OK
)
for %%w in (20 1) do (
 slab.exe "inf" %%w 5 01234 FW3Ast.dll >ResultsGen3D483\inf-%%w.csv 2>err.txt || exit /b 2
 echo inf %%w OK
)
for %%w in (20 1) do (
 slab.exe "mof" %%w 5 01234 FW3Ast.dll >ResultsGen3D483\mof-%%w.csv 2>err.txt || exit /b 2
 echo mof %%w OK
)
for %%w in (20 1) do (
 slab.exe "eng" %%w 5 01234 FW3Ast.dll >ResultsGen3D483\eng-%%w.csv 2>err.txt || exit /b 2
 echo eng %%w OK
)
exit /b 0
