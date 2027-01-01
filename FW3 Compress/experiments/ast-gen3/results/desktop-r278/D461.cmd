@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D461 || exit /b 1
for %%w in (20) do (
 bench.exe "drivers" %%w 4 0321 FW3Ast.dll >ResultsGen3D461\drivers-%%w.csv 2>err.txt || exit /b 2
 echo drivers %%w OK
)
for %%w in (20) do (
 bench.exe "libraries" %%w 4 0321 FW3Ast.dll >ResultsGen3D461\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
for %%w in (20) do (
 bench.exe "..\AST948Bench1231\Baseline\01-easy" %%w 4 0321 FW3Ast.dll >ResultsGen3D461\01-easy-%%w.csv 2>err.txt || exit /b 2
 echo 01-easy %%w OK
)
for %%w in (20) do (
 bench.exe "programs" %%w 4 0321 FW3Ast.dll >ResultsGen3D461\programs-%%w.csv 2>err.txt || exit /b 2
 echo programs %%w OK
)
for %%w in (20) do (
 bench.exe "managed" %%w 4 0321 FW3Ast.dll >ResultsGen3D461\managed-%%w.csv 2>err.txt || exit /b 2
 echo managed %%w OK
)
for %%w in (20) do (
 bench.exe "..\AST948Bench1231\Baseline\02-medium" %%w 4 0321 FW3Ast.dll >ResultsGen3D461\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
exit /b 0
