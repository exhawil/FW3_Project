@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D467 || exit /b 1
for %%w in (20) do (
 lane.exe "..\AST948Bench1231\Baseline\02-medium" %%w 4 01 FW3Ast.dll >ResultsGen3D467\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (20) do (
 lane.exe "libraries" %%w 4 01 FW3Ast.dll >ResultsGen3D467\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
for %%w in (20) do (
 lane.exe "..\AST948Bench1231\Baseline\01-easy" %%w 4 01 FW3Ast.dll >ResultsGen3D467\01-easy-%%w.csv 2>err.txt || exit /b 2
 echo 01-easy %%w OK
)
for %%w in (20) do (
 lane.exe "..\AST948Bench1231\Baseline\03-hard" %%w 4 01 FW3Ast.dll >ResultsGen3D467\03-hard-%%w.csv 2>err.txt || exit /b 2
 echo 03-hard %%w OK
)
for %%w in (20) do (
 lane.exe "..\AST948Bench1231\Baseline\04-random" %%w 4 01 FW3Ast.dll >ResultsGen3D467\04-random-%%w.csv 2>err.txt || exit /b 2
 echo 04-random %%w OK
)
for %%w in (20) do (
 lane.exe "managed" %%w 4 01 FW3Ast.dll >ResultsGen3D467\managed-%%w.csv 2>err.txt || exit /b 2
 echo managed %%w OK
)
for %%w in (20) do (
 lane.exe "wow" %%w 4 01 FW3Ast.dll >ResultsGen3D467\wow-%%w.csv 2>err.txt || exit /b 2
 echo wow %%w OK
)
for %%w in (20) do (
 lane.exe "programs" %%w 4 01 FW3Ast.dll >ResultsGen3D467\programs-%%w.csv 2>err.txt || exit /b 2
 echo programs %%w OK
)
for %%w in (20) do (
 lane.exe "drivers" %%w 4 01 FW3Ast.dll >ResultsGen3D467\drivers-%%w.csv 2>err.txt || exit /b 2
 echo drivers %%w OK
)
for %%w in (20) do (
 lane.exe "late" %%w 4 01 FW3Ast.dll >ResultsGen3D467\late-%%w.csv 2>err.txt || exit /b 2
 echo late %%w OK
)
exit /b 0
