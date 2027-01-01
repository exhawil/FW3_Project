@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D465 || exit /b 1
for %%w in (20) do (
 clean.exe "late" %%w 8 01 FW3Ast.dll >ResultsGen3D465\late-%%w.csv 2>err.txt || exit /b 2
 echo late %%w OK
)
for %%w in (20) do (
 clean.exe "wow" %%w 8 01 FW3Ast.dll >ResultsGen3D465\wow-%%w.csv 2>err.txt || exit /b 2
 echo wow %%w OK
)
for %%w in (20) do (
 clean.exe "managed" %%w 8 01 FW3Ast.dll >ResultsGen3D465\managed-%%w.csv 2>err.txt || exit /b 2
 echo managed %%w OK
)
for %%w in (20) do (
 clean.exe "..\AST948Bench1231\Baseline\01-easy" %%w 8 01 FW3Ast.dll >ResultsGen3D465\01-easy-%%w.csv 2>err.txt || exit /b 2
 echo 01-easy %%w OK
)
for %%w in (20) do (
 clean.exe "programs" %%w 8 01 FW3Ast.dll >ResultsGen3D465\programs-%%w.csv 2>err.txt || exit /b 2
 echo programs %%w OK
)
for %%w in (20) do (
 clean.exe "drivers" %%w 8 01 FW3Ast.dll >ResultsGen3D465\drivers-%%w.csv 2>err.txt || exit /b 2
 echo drivers %%w OK
)
for %%w in (20) do (
 clean.exe "libraries" %%w 8 01 FW3Ast.dll >ResultsGen3D465\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
for %%w in (20) do (
 clean.exe "..\AST948Bench1231\Baseline\02-medium" %%w 8 01 FW3Ast.dll >ResultsGen3D465\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
exit /b 0
