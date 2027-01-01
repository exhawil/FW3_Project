@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D464 || exit /b 1
for %%w in (20) do (
 bench.exe "..\AST948Bench1231\Baseline\02-medium" %%w 6 054321 FW3Ast.dll >ResultsGen3D464\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (20) do (
 bench.exe "libraries" %%w 6 054321 FW3Ast.dll >ResultsGen3D464\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
for %%w in (20) do (
 bench.exe "managed" %%w 6 054321 FW3Ast.dll >ResultsGen3D464\managed-%%w.csv 2>err.txt || exit /b 2
 echo managed %%w OK
)
exit /b 0
