@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D450 || exit /b 1
for %%w in (20) do (
 plain.exe "..\AST948Bench1231\Baseline\02-medium" %%w 6 10 FW3Ast.dll >ResultsGen3D450\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (20) do (
 plain.exe "..\AST948Bench1231\Baseline\01-easy" %%w 6 10 FW3Ast.dll >ResultsGen3D450\01-easy-%%w.csv 2>err.txt || exit /b 2
 echo 01-easy %%w OK
)
for %%w in (20) do (
 plain.exe "libraries" %%w 6 10 FW3Ast.dll >ResultsGen3D450\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
for %%w in (20) do (
 plain.exe "managed" %%w 6 10 FW3Ast.dll >ResultsGen3D450\managed-%%w.csv 2>err.txt || exit /b 2
 echo managed %%w OK
)
for %%w in (20) do (
 plain.exe "programs" %%w 6 10 FW3Ast.dll >ResultsGen3D450\programs-%%w.csv 2>err.txt || exit /b 2
 echo programs %%w OK
)
for %%w in (20) do (
 plain.exe "drivers" %%w 6 10 FW3Ast.dll >ResultsGen3D450\drivers-%%w.csv 2>err.txt || exit /b 2
 echo drivers %%w OK
)
exit /b 0
