@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D455 || exit /b 1
for %%w in (20) do (
 guard.exe "libraries" %%w 10 10 FW3Ast.dll >ResultsGen3D455\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
for %%w in (20) do (
 guard.exe "..\AST948Bench1231\Baseline\02-medium" %%w 10 10 FW3Ast.dll >ResultsGen3D455\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (20) do (
 guard.exe "..\AST948Bench1231\Baseline\01-easy" %%w 10 10 FW3Ast.dll >ResultsGen3D455\01-easy-%%w.csv 2>err.txt || exit /b 2
 echo 01-easy %%w OK
)
for %%w in (20) do (
 guard.exe "managed" %%w 10 10 FW3Ast.dll >ResultsGen3D455\managed-%%w.csv 2>err.txt || exit /b 2
 echo managed %%w OK
)
for %%w in (20) do (
 guard.exe "late" %%w 10 10 FW3Ast.dll >ResultsGen3D455\late-%%w.csv 2>err.txt || exit /b 2
 echo late %%w OK
)
for %%w in (20) do (
 guard.exe "wow" %%w 10 10 FW3Ast.dll >ResultsGen3D455\wow-%%w.csv 2>err.txt || exit /b 2
 echo wow %%w OK
)
for %%w in (20) do (
 guard.exe "fonts" %%w 10 10 FW3Ast.dll >ResultsGen3D455\fonts-%%w.csv 2>err.txt || exit /b 2
 echo fonts %%w OK
)
exit /b 0
