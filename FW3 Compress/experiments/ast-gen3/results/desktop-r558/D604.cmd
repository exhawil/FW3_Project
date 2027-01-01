@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D604 || exit /b 1
for %%w in (20) do (
 compare.exe "managed" %%w 8 01 FW3Ast.dll >ResultsGen3D604\managed-%%w.csv 2>err.txt || exit /b 2
 echo managed %%w OK
)
for %%w in (20) do (
 compare.exe "libraries" %%w 8 01 FW3Ast.dll >ResultsGen3D604\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
for %%w in (20) do (
 compare.exe "components" %%w 8 01 FW3Ast.dll >ResultsGen3D604\components-%%w.csv 2>err.txt || exit /b 2
 echo components %%w OK
)
for %%w in (20) do (
 compare.exe "original" %%w 8 01 FW3Ast.dll >ResultsGen3D604\original-%%w.csv 2>err.txt || exit /b 2
 echo original %%w OK
)
for %%w in (20) do (
 compare.exe "..\AST948Bench1231\Baseline\02-medium" %%w 8 01 FW3Ast.dll >ResultsGen3D604\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (20) do (
 compare.exe "wow" %%w 8 01 FW3Ast.dll >ResultsGen3D604\wow-%%w.csv 2>err.txt || exit /b 2
 echo wow %%w OK
)
exit /b 0
