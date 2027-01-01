@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D600 || exit /b 1
for %%w in (20) do (
 trio.exe "managed" %%w 1 012345678 FW3Ast.dll >ResultsGen3D600\managed-%%w.csv 2>err.txt || exit /b 2
 echo managed %%w OK
)
for %%w in (20) do (
 trio.exe "libraries" %%w 1 012345678 FW3Ast.dll >ResultsGen3D600\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
for %%w in (20) do (
 trio.exe "components" %%w 1 012345678 FW3Ast.dll >ResultsGen3D600\components-%%w.csv 2>err.txt || exit /b 2
 echo components %%w OK
)
for %%w in (20) do (
 trio.exe "original" %%w 1 012345678 FW3Ast.dll >ResultsGen3D600\original-%%w.csv 2>err.txt || exit /b 2
 echo original %%w OK
)
for %%w in (20) do (
 trio.exe "..\AST948Bench1231\Baseline\02-medium" %%w 1 012345678 FW3Ast.dll >ResultsGen3D600\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (20) do (
 trio.exe "wow" %%w 1 012345678 FW3Ast.dll >ResultsGen3D600\wow-%%w.csv 2>err.txt || exit /b 2
 echo wow %%w OK
)
exit /b 0
