@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D655 || exit /b 1
for %%w in (8 2) do (
 auto.exe "..\AST948Bench1231\Baseline\02-medium" %%w 5 10 FW3Ast.dll >ResultsGen3D655\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (8 2) do (
 auto.exe "repository" %%w 5 10 FW3Ast.dll >ResultsGen3D655\repository-%%w.csv 2>err.txt || exit /b 2
 echo repository %%w OK
)
for %%w in (8 2) do (
 auto.exe "libraries" %%w 5 10 FW3Ast.dll >ResultsGen3D655\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
for %%w in (8 2) do (
 auto.exe "managed" %%w 5 10 FW3Ast.dll >ResultsGen3D655\managed-%%w.csv 2>err.txt || exit /b 2
 echo managed %%w OK
)
exit /b 0
