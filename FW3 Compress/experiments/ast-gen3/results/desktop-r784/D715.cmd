@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D715 || exit /b 1
for %%w in (1) do (
 combo.exe "..\AST948Bench1231\Baseline\01-easy" %%w 4 01 FW3Ast.dll >ResultsGen3D715\01-easy-%%w.csv 2>err.txt || exit /b 2
 echo 01-easy %%w OK
)
for %%w in (1) do (
 combo.exe "..\AST948Bench1231\Baseline\02-medium" %%w 4 01 FW3Ast.dll >ResultsGen3D715\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (1) do (
 combo.exe "original" %%w 4 01 FW3Ast.dll >ResultsGen3D715\original-%%w.csv 2>err.txt || exit /b 2
 echo original %%w OK
)
for %%w in (1) do (
 combo.exe "repository" %%w 4 01 FW3Ast.dll >ResultsGen3D715\repository-%%w.csv 2>err.txt || exit /b 2
 echo repository %%w OK
)
for %%w in (1) do (
 combo.exe "managed" %%w 4 01 FW3Ast.dll >ResultsGen3D715\managed-%%w.csv 2>err.txt || exit /b 2
 echo managed %%w OK
)
for %%w in (1) do (
 combo.exe "raster" %%w 4 01 FW3Ast.dll >ResultsGen3D715\raster-%%w.csv 2>err.txt || exit /b 2
 echo raster %%w OK
)
for %%w in (1) do (
 combo.exe "libraries" %%w 4 01 FW3Ast.dll >ResultsGen3D715\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
for %%w in (1) do (
 combo.exe "jumbo" %%w 4 01 FW3Ast.dll >ResultsGen3D715\jumbo-%%w.csv 2>err.txt || exit /b 2
 echo jumbo %%w OK
)
for %%w in (1) do (
 combo.exe "legacy32" %%w 4 01 FW3Ast.dll >ResultsGen3D715\legacy32-%%w.csv 2>err.txt || exit /b 2
 echo legacy32 %%w OK
)
for %%w in (1) do (
 combo.exe "components" %%w 4 01 FW3Ast.dll >ResultsGen3D715\components-%%w.csv 2>err.txt || exit /b 2
 echo components %%w OK
)
for %%w in (1) do (
 combo.exe "drivers" %%w 4 01 FW3Ast.dll >ResultsGen3D715\drivers-%%w.csv 2>err.txt || exit /b 2
 echo drivers %%w OK
)
for %%w in (1) do (
 combo.exe "wow" %%w 4 01 FW3Ast.dll >ResultsGen3D715\wow-%%w.csv 2>err.txt || exit /b 2
 echo wow %%w OK
)
exit /b 0
