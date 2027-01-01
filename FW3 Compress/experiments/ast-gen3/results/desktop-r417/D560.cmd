@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D560 || exit /b 1
for %%w in (20) do (
 three.exe "inverted" %%w 6 210 FW3Ast.dll >ResultsGen3D560\inverted-%%w.csv 2>err.txt || exit /b 2
 echo inverted %%w OK
)
for %%w in (20) do (
 three.exe "..\AST948Bench1231\Baseline\02-medium" %%w 6 210 FW3Ast.dll >ResultsGen3D560\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
exit /b 0
