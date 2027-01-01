@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D459 || exit /b 1
for %%w in (20) do (
 reference.exe "late" %%w 10 01 FW3Ast.dll >ResultsGen3D459\late-%%w.csv 2>err.txt || exit /b 2
 echo late %%w OK
)
for %%w in (20) do (
 reference.exe "wow" %%w 10 01 FW3Ast.dll >ResultsGen3D459\wow-%%w.csv 2>err.txt || exit /b 2
 echo wow %%w OK
)
for %%w in (20) do (
 reference.exe "managed" %%w 10 01 FW3Ast.dll >ResultsGen3D459\managed-%%w.csv 2>err.txt || exit /b 2
 echo managed %%w OK
)
for %%w in (20) do (
 reference.exe "..\AST948Bench1231\Baseline\01-easy" %%w 10 01 FW3Ast.dll >ResultsGen3D459\01-easy-%%w.csv 2>err.txt || exit /b 2
 echo 01-easy %%w OK
)
for %%w in (20) do (
 reference.exe "libraries" %%w 10 01 FW3Ast.dll >ResultsGen3D459\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
for %%w in (20) do (
 reference.exe "..\AST948Bench1231\Baseline\02-medium" %%w 10 01 FW3Ast.dll >ResultsGen3D459\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
exit /b 0
