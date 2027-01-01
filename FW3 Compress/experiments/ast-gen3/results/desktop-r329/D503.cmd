@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D503 || exit /b 1
for %%w in (20) do (
 wave.exe "inf" %%w 8 01234567 FW3Ast.dll >ResultsGen3D503\inf-%%w.csv 2>err.txt || exit /b 2
 echo inf %%w OK
)
for %%w in (20) do (
 wave.exe "wide" %%w 8 01234567 FW3Ast.dll >ResultsGen3D503\wide-%%w.csv 2>err.txt || exit /b 2
 echo wide %%w OK
)
exit /b 0
