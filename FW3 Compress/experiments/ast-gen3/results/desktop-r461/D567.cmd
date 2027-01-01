@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D567 || exit /b 1
for %%w in (20) do (
 risk.exe "inverted" %%w 4 01234567 FW3Ast.dll >ResultsGen3D567\inverted-%%w.csv 2>err.txt || exit /b 2
 echo inverted %%w OK
)
for %%w in (20) do (
 risk.exe "..\AST948Bench1231\Baseline\02-medium" %%w 4 01234567 FW3Ast.dll >ResultsGen3D567\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (20) do (
 risk.exe "rotated" %%w 4 01234567 FW3Ast.dll >ResultsGen3D567\rotated-%%w.csv 2>err.txt || exit /b 2
 echo rotated %%w OK
)
for %%w in (20) do (
 risk.exe "wow" %%w 4 01234567 FW3Ast.dll >ResultsGen3D567\wow-%%w.csv 2>err.txt || exit /b 2
 echo wow %%w OK
)
for %%w in (20) do (
 risk.exe "managed" %%w 4 01234567 FW3Ast.dll >ResultsGen3D567\managed-%%w.csv 2>err.txt || exit /b 2
 echo managed %%w OK
)
exit /b 0
