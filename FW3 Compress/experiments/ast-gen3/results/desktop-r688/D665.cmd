@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D665 || exit /b 1
for %%w in (20) do (
 observe.exe "..\AST948Bench1231\Baseline\02-medium" %%w 0 14 FW3Ast.dll >ResultsGen3D665\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (20) do (
 observe.exe "repository" %%w 0 14 FW3Ast.dll >ResultsGen3D665\repository-%%w.csv 2>err.txt || exit /b 2
 echo repository %%w OK
)
for %%w in (20) do (
 observe.exe "libraries" %%w 0 14 FW3Ast.dll >ResultsGen3D665\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
for %%w in (20) do (
 observe.exe "managed" %%w 0 14 FW3Ast.dll >ResultsGen3D665\managed-%%w.csv 2>err.txt || exit /b 2
 echo managed %%w OK
)
for %%w in (20) do (
 observe.exe "fonts" %%w 0 14 FW3Ast.dll >ResultsGen3D665\fonts-%%w.csv 2>err.txt || exit /b 2
 echo fonts %%w OK
)
for %%w in (20) do (
 observe.exe "original" %%w 0 14 FW3Ast.dll >ResultsGen3D665\original-%%w.csv 2>err.txt || exit /b 2
 echo original %%w OK
)
exit /b 0
