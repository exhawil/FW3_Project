@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D532 || exit /b 1
for %%w in (20) do (
 blend.exe "..\AST948Bench1231\Baseline\02-medium" %%w 7 0654321 FW3Ast.dll >ResultsGen3D532\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (20) do (
 blend.exe "managed" %%w 7 0654321 FW3Ast.dll >ResultsGen3D532\managed-%%w.csv 2>err.txt || exit /b 2
 echo managed %%w OK
)
for %%w in (20) do (
 blend.exe "programs" %%w 7 0654321 FW3Ast.dll >ResultsGen3D532\programs-%%w.csv 2>err.txt || exit /b 2
 echo programs %%w OK
)
for %%w in (20) do (
 blend.exe "drivers" %%w 7 0654321 FW3Ast.dll >ResultsGen3D532\drivers-%%w.csv 2>err.txt || exit /b 2
 echo drivers %%w OK
)
for %%w in (20) do (
 blend.exe "wow" %%w 7 0654321 FW3Ast.dll >ResultsGen3D532\wow-%%w.csv 2>err.txt || exit /b 2
 echo wow %%w OK
)
for %%w in (20) do (
 blend.exe "late" %%w 7 0654321 FW3Ast.dll >ResultsGen3D532\late-%%w.csv 2>err.txt || exit /b 2
 echo late %%w OK
)
exit /b 0
