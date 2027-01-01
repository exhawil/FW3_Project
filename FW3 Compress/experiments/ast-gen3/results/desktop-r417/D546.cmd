@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D546 || exit /b 1
for %%w in (20) do (
 deep.exe "..\AST948Bench1231\Baseline\02-medium" %%w 4 0123456 FW3Ast.dll >ResultsGen3D546\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (20) do (
 deep.exe "inverted" %%w 4 0123456 FW3Ast.dll >ResultsGen3D546\inverted-%%w.csv 2>err.txt || exit /b 2
 echo inverted %%w OK
)
for %%w in (20) do (
 deep.exe "..\AST948Bench1231\Baseline\03-hard" %%w 4 0123456 FW3Ast.dll >ResultsGen3D546\03-hard-%%w.csv 2>err.txt || exit /b 2
 echo 03-hard %%w OK
)
for %%w in (20) do (
 deep.exe "..\AST948Bench1231\Baseline\01-easy" %%w 4 0123456 FW3Ast.dll >ResultsGen3D546\01-easy-%%w.csv 2>err.txt || exit /b 2
 echo 01-easy %%w OK
)
exit /b 0
