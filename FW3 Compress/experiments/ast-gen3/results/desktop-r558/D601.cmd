@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D601 || exit /b 1
for %%w in (20) do (
 fusion.exe "managed" %%w 2 0123456 FW3Ast.dll >ResultsGen3D601\managed-%%w.csv 2>err.txt || exit /b 2
 echo managed %%w OK
)
for %%w in (20) do (
 fusion.exe "libraries" %%w 2 0123456 FW3Ast.dll >ResultsGen3D601\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
for %%w in (20) do (
 fusion.exe "components" %%w 2 0123456 FW3Ast.dll >ResultsGen3D601\components-%%w.csv 2>err.txt || exit /b 2
 echo components %%w OK
)
for %%w in (20) do (
 fusion.exe "original" %%w 2 0123456 FW3Ast.dll >ResultsGen3D601\original-%%w.csv 2>err.txt || exit /b 2
 echo original %%w OK
)
for %%w in (20) do (
 fusion.exe "..\AST948Bench1231\Baseline\02-medium" %%w 2 0123456 FW3Ast.dll >ResultsGen3D601\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (20) do (
 fusion.exe "wow" %%w 2 0123456 FW3Ast.dll >ResultsGen3D601\wow-%%w.csv 2>err.txt || exit /b 2
 echo wow %%w OK
)
exit /b 0
