@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D457 || exit /b 1
for %%w in (8) do (
 final.exe "..\AST948Bench1231\Baseline\02-medium" %%w 6 10 FW3Ast.dll >ResultsGen3D457\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (8) do (
 final.exe "libraries" %%w 6 10 FW3Ast.dll >ResultsGen3D457\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
for %%w in (8) do (
 final.exe "..\AST948Bench1231\Baseline\01-easy" %%w 6 10 FW3Ast.dll >ResultsGen3D457\01-easy-%%w.csv 2>err.txt || exit /b 2
 echo 01-easy %%w OK
)
for %%w in (8) do (
 final.exe "managed" %%w 6 10 FW3Ast.dll >ResultsGen3D457\managed-%%w.csv 2>err.txt || exit /b 2
 echo managed %%w OK
)
exit /b 0
