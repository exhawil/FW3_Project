@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D538 || exit /b 1
for %%w in (20) do (
 reduce.exe "..\AST948Bench1231\Baseline\02-medium" %%w 7 0123456 FW3Ast.dll >ResultsGen3D538\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (20) do (
 reduce.exe "inverted" %%w 7 0123456 FW3Ast.dll >ResultsGen3D538\inverted-%%w.csv 2>err.txt || exit /b 2
 echo inverted %%w OK
)
exit /b 0
