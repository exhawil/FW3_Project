@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D449 || exit /b 1
for %%w in (20) do (
 bench.exe "..\AST948Bench1231\Baseline\01-easy" %%w 4 0135 FW3Ast.dll >ResultsGen3D449\01-easy-%%w.csv 2>err.txt || exit /b 2
 echo 01-easy %%w OK
)
for %%w in (20) do (
 bench.exe "libraries" %%w 4 0135 FW3Ast.dll >ResultsGen3D449\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
for %%w in (20) do (
 bench.exe "managed" %%w 4 0135 FW3Ast.dll >ResultsGen3D449\managed-%%w.csv 2>err.txt || exit /b 2
 echo managed %%w OK
)
for %%w in (20) do (
 bench.exe "programs" %%w 4 0135 FW3Ast.dll >ResultsGen3D449\programs-%%w.csv 2>err.txt || exit /b 2
 echo programs %%w OK
)
for %%w in (20) do (
 bench.exe "drivers" %%w 4 0135 FW3Ast.dll >ResultsGen3D449\drivers-%%w.csv 2>err.txt || exit /b 2
 echo drivers %%w OK
)
exit /b 0
