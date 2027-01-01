@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D488 || exit /b 1
for %%w in (20) do (
 order.exe "inf" %%w 12 012345 FW3Ast.dll >ResultsGen3D488\inf-%%w.csv 2>err.txt || exit /b 2
 echo inf %%w OK
)
for %%w in (20) do (
 order.exe "wide" %%w 12 012345 FW3Ast.dll >ResultsGen3D488\wide-%%w.csv 2>err.txt || exit /b 2
 echo wide %%w OK
)
exit /b 0
