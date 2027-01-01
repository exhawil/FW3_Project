@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D703 || exit /b 1
for %%w in (1) do (
 paired.exe "..\AST948Bench1231\Baseline\01-easy" %%w 6 01 FW3Ast.dll >ResultsGen3D703\01-easy-%%w.csv 2>err.txt || exit /b 2
 echo 01-easy %%w OK
)
for %%w in (1) do (
 paired.exe "..\AST948Bench1231\Baseline\02-medium" %%w 6 01 FW3Ast.dll >ResultsGen3D703\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (1) do (
 paired.exe "original" %%w 6 01 FW3Ast.dll >ResultsGen3D703\original-%%w.csv 2>err.txt || exit /b 2
 echo original %%w OK
)
for %%w in (1) do (
 paired.exe "repository" %%w 6 01 FW3Ast.dll >ResultsGen3D703\repository-%%w.csv 2>err.txt || exit /b 2
 echo repository %%w OK
)
for %%w in (1) do (
 paired.exe "managed" %%w 6 01 FW3Ast.dll >ResultsGen3D703\managed-%%w.csv 2>err.txt || exit /b 2
 echo managed %%w OK
)
for %%w in (1) do (
 paired.exe "raster" %%w 6 01 FW3Ast.dll >ResultsGen3D703\raster-%%w.csv 2>err.txt || exit /b 2
 echo raster %%w OK
)
for %%w in (1) do (
 paired.exe "libraries" %%w 6 01 FW3Ast.dll >ResultsGen3D703\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
for %%w in (1) do (
 paired.exe "jumbo" %%w 6 01 FW3Ast.dll >ResultsGen3D703\jumbo-%%w.csv 2>err.txt || exit /b 2
 echo jumbo %%w OK
)
for %%w in (1) do (
 paired.exe "legacy32" %%w 6 01 FW3Ast.dll >ResultsGen3D703\legacy32-%%w.csv 2>err.txt || exit /b 2
 echo legacy32 %%w OK
)
for %%w in (1) do (
 paired.exe "components" %%w 6 01 FW3Ast.dll >ResultsGen3D703\components-%%w.csv 2>err.txt || exit /b 2
 echo components %%w OK
)
for %%w in (1) do (
 paired.exe "drivers" %%w 6 01 FW3Ast.dll >ResultsGen3D703\drivers-%%w.csv 2>err.txt || exit /b 2
 echo drivers %%w OK
)
for %%w in (1) do (
 paired.exe "wow" %%w 6 01 FW3Ast.dll >ResultsGen3D703\wow-%%w.csv 2>err.txt || exit /b 2
 echo wow %%w OK
)
exit /b 0
