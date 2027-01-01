@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D462 || exit /b 1
for %%w in (20) do (
 clean.exe "..\AST948Bench1231\Baseline\02-medium" %%w 8 10 FW3Ast.dll >ResultsGen3D462\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (20) do (
 clean.exe "libraries" %%w 8 10 FW3Ast.dll >ResultsGen3D462\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
for %%w in (20) do (
 clean.exe "..\AST948Bench1231\Baseline\01-easy" %%w 8 10 FW3Ast.dll >ResultsGen3D462\01-easy-%%w.csv 2>err.txt || exit /b 2
 echo 01-easy %%w OK
)
for %%w in (20) do (
 clean.exe "managed" %%w 8 10 FW3Ast.dll >ResultsGen3D462\managed-%%w.csv 2>err.txt || exit /b 2
 echo managed %%w OK
)
for %%w in (20) do (
 clean.exe "programs" %%w 8 10 FW3Ast.dll >ResultsGen3D462\programs-%%w.csv 2>err.txt || exit /b 2
 echo programs %%w OK
)
for %%w in (20) do (
 clean.exe "drivers" %%w 8 10 FW3Ast.dll >ResultsGen3D462\drivers-%%w.csv 2>err.txt || exit /b 2
 echo drivers %%w OK
)
for %%w in (20) do (
 clean.exe "wow" %%w 8 10 FW3Ast.dll >ResultsGen3D462\wow-%%w.csv 2>err.txt || exit /b 2
 echo wow %%w OK
)
for %%w in (20) do (
 clean.exe "late" %%w 8 10 FW3Ast.dll >ResultsGen3D462\late-%%w.csv 2>err.txt || exit /b 2
 echo late %%w OK
)
exit /b 0
