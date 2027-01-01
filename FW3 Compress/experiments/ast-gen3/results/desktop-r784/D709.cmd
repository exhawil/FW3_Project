@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D709 || exit /b 1
for %%w in (20 1) do (
 stress.exe "dense" %%w 5 01 FW3Ast.dll >ResultsGen3D709\dense-%%w.csv 2>err.txt || exit /b 2
 echo dense %%w OK
)
for %%w in (20 1) do (
 stress.exe "period" %%w 5 01 FW3Ast.dll >ResultsGen3D709\period-%%w.csv 2>err.txt || exit /b 2
 echo period %%w OK
)
for %%w in (20 1) do (
 stress.exe "long" %%w 5 01 FW3Ast.dll >ResultsGen3D709\long-%%w.csv 2>err.txt || exit /b 2
 echo long %%w OK
)
for %%w in (20 1) do (
 stress.exe "small" %%w 5 01 FW3Ast.dll >ResultsGen3D709\small-%%w.csv 2>err.txt || exit /b 2
 echo small %%w OK
)
exit /b 0
