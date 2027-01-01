@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D659 || exit /b 1
for %%w in (20) do (
 auto.exe "repository" %%w 12 10 FW3Ast.dll >ResultsGen3D659\repository-%%w.csv 2>err.txt || exit /b 2
 echo repository %%w OK
)
for %%w in (20) do (
 auto.exe "..\AST948Bench1231\Baseline\02-medium" %%w 12 10 FW3Ast.dll >ResultsGen3D659\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (20) do (
 auto.exe "fonts" %%w 12 10 FW3Ast.dll >ResultsGen3D659\fonts-%%w.csv 2>err.txt || exit /b 2
 echo fonts %%w OK
)
for %%w in (20) do (
 auto.exe "original" %%w 12 10 FW3Ast.dll >ResultsGen3D659\original-%%w.csv 2>err.txt || exit /b 2
 echo original %%w OK
)
for %%w in (20) do (
 auto.exe "libraries" %%w 12 10 FW3Ast.dll >ResultsGen3D659\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
exit /b 0
