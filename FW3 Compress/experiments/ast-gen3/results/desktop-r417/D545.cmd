@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D545 || exit /b 1
for %%w in (20) do (
 pre.exe "..\AST948Bench1231\Baseline\02-medium" %%w 4 07654321 FW3Ast.dll >ResultsGen3D545\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (20) do (
 pre.exe "inverted" %%w 4 07654321 FW3Ast.dll >ResultsGen3D545\inverted-%%w.csv 2>err.txt || exit /b 2
 echo inverted %%w OK
)
exit /b 0
