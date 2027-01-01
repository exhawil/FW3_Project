@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D671 || exit /b 1
for %%w in (20) do (
 damage.exe "..\AST948Bench1231\Baseline\02-medium" %%w 1 1 FW3Ast.dll >ResultsGen3D671\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (20) do (
 damage.exe "repository" %%w 1 1 FW3Ast.dll >ResultsGen3D671\repository-%%w.csv 2>err.txt || exit /b 2
 echo repository %%w OK
)
for %%w in (20) do (
 damage.exe "libraries" %%w 1 1 FW3Ast.dll >ResultsGen3D671\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
for %%w in (20) do (
 damage.exe "managed" %%w 1 1 FW3Ast.dll >ResultsGen3D671\managed-%%w.csv 2>err.txt || exit /b 2
 echo managed %%w OK
)
exit /b 0
