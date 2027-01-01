@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D452 || exit /b 1
for %%w in (20) do (
 rank.exe "..\AST948Bench1231\Baseline\02-medium" %%w 6 012345 FW3Ast.dll >ResultsGen3D452\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (20) do (
 rank.exe "libraries" %%w 6 012345 FW3Ast.dll >ResultsGen3D452\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
for %%w in (20) do (
 rank.exe "..\AST948Bench1231\Baseline\01-easy" %%w 6 012345 FW3Ast.dll >ResultsGen3D452\01-easy-%%w.csv 2>err.txt || exit /b 2
 echo 01-easy %%w OK
)
exit /b 0
