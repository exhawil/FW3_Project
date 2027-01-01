@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D603 || exit /b 1
for %%w in (20) do (
 fusion.exe "managed" %%w 2 0654321 FW3Ast.dll >ResultsGen3D603\managed-%%w.csv 2>err.txt || exit /b 2
 echo managed %%w OK
)
for %%w in (20) do (
 fusion.exe "libraries" %%w 2 0654321 FW3Ast.dll >ResultsGen3D603\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
for %%w in (20) do (
 fusion.exe "components" %%w 2 0654321 FW3Ast.dll >ResultsGen3D603\components-%%w.csv 2>err.txt || exit /b 2
 echo components %%w OK
)
for %%w in (20) do (
 fusion.exe "original" %%w 2 0654321 FW3Ast.dll >ResultsGen3D603\original-%%w.csv 2>err.txt || exit /b 2
 echo original %%w OK
)
for %%w in (20) do (
 fusion.exe "..\AST948Bench1231\Baseline\02-medium" %%w 2 0654321 FW3Ast.dll >ResultsGen3D603\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (20) do (
 fusion.exe "wow" %%w 2 0654321 FW3Ast.dll >ResultsGen3D603\wow-%%w.csv 2>err.txt || exit /b 2
 echo wow %%w OK
)
exit /b 0
