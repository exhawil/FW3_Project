@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D485 || exit /b 1
for %%w in (20) do (
 balanced.exe "mof" %%w 7 0654321 FW3Ast.dll >ResultsGen3D485\mof-%%w.csv 2>err.txt || exit /b 2
 echo mof %%w OK
)
for %%w in (20) do (
 balanced.exe "inf" %%w 7 0654321 FW3Ast.dll >ResultsGen3D485\inf-%%w.csv 2>err.txt || exit /b 2
 echo inf %%w OK
)
for %%w in (20) do (
 balanced.exe "wide" %%w 7 0654321 FW3Ast.dll >ResultsGen3D485\wide-%%w.csv 2>err.txt || exit /b 2
 echo wide %%w OK
)
exit /b 0
