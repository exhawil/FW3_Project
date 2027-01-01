@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D669 || exit /b 1
for %%w in (20) do (
 light.exe "..\AST948Bench1231\Baseline\02-medium" %%w 7 0123456 FW3Ast.dll >ResultsGen3D669\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (20) do (
 light.exe "repository" %%w 7 0123456 FW3Ast.dll >ResultsGen3D669\repository-%%w.csv 2>err.txt || exit /b 2
 echo repository %%w OK
)
for %%w in (20) do (
 light.exe "libraries" %%w 7 0123456 FW3Ast.dll >ResultsGen3D669\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
for %%w in (20) do (
 light.exe "managed" %%w 7 0123456 FW3Ast.dll >ResultsGen3D669\managed-%%w.csv 2>err.txt || exit /b 2
 echo managed %%w OK
)
exit /b 0
