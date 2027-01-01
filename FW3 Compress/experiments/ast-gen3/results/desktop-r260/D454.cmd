@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D454 || exit /b 1
for %%w in (20) do (
 joined.exe "..\AST948Bench1231\Baseline\02-medium" %%w 8 01 FW3Ast.dll >ResultsGen3D454\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (20) do (
 joined.exe "libraries" %%w 8 01 FW3Ast.dll >ResultsGen3D454\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
for %%w in (20) do (
 joined.exe "managed" %%w 8 01 FW3Ast.dll >ResultsGen3D454\managed-%%w.csv 2>err.txt || exit /b 2
 echo managed %%w OK
)
for %%w in (20) do (
 joined.exe "..\AST948Bench1231\Baseline\01-easy" %%w 8 01 FW3Ast.dll >ResultsGen3D454\01-easy-%%w.csv 2>err.txt || exit /b 2
 echo 01-easy %%w OK
)
for %%w in (20) do (
 joined.exe "programs" %%w 8 01 FW3Ast.dll >ResultsGen3D454\programs-%%w.csv 2>err.txt || exit /b 2
 echo programs %%w OK
)
for %%w in (20) do (
 joined.exe "drivers" %%w 8 01 FW3Ast.dll >ResultsGen3D454\drivers-%%w.csv 2>err.txt || exit /b 2
 echo drivers %%w OK
)
for %%w in (20) do (
 joined.exe "..\AST948Bench1231\Baseline\03-hard" %%w 8 01 FW3Ast.dll >ResultsGen3D454\03-hard-%%w.csv 2>err.txt || exit /b 2
 echo 03-hard %%w OK
)
for %%w in (20) do (
 joined.exe "..\AST948Bench1231\Baseline\04-random" %%w 8 01 FW3Ast.dll >ResultsGen3D454\04-random-%%w.csv 2>err.txt || exit /b 2
 echo 04-random %%w OK
)
exit /b 0
