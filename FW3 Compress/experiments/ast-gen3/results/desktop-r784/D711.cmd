@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D711 || exit /b 1
for %%w in (20 1) do (
 paired.exe "..\AST948Bench1231\Baseline\01-easy" %%w 5 10 FW3Ast.dll >ResultsGen3D711\01-easy-%%w.csv 2>err.txt || exit /b 2
 echo 01-easy %%w OK
)
for %%w in (20 1) do (
 paired.exe "..\AST948Bench1231\Baseline\02-medium" %%w 5 10 FW3Ast.dll >ResultsGen3D711\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (20 1) do (
 paired.exe "original" %%w 5 10 FW3Ast.dll >ResultsGen3D711\original-%%w.csv 2>err.txt || exit /b 2
 echo original %%w OK
)
for %%w in (20 1) do (
 paired.exe "repository" %%w 5 10 FW3Ast.dll >ResultsGen3D711\repository-%%w.csv 2>err.txt || exit /b 2
 echo repository %%w OK
)
for %%w in (20 1) do (
 paired.exe "managed" %%w 5 10 FW3Ast.dll >ResultsGen3D711\managed-%%w.csv 2>err.txt || exit /b 2
 echo managed %%w OK
)
for %%w in (20 1) do (
 paired.exe "raster" %%w 5 10 FW3Ast.dll >ResultsGen3D711\raster-%%w.csv 2>err.txt || exit /b 2
 echo raster %%w OK
)
for %%w in (20 1) do (
 paired.exe "libraries" %%w 5 10 FW3Ast.dll >ResultsGen3D711\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
for %%w in (20 1) do (
 paired.exe "jumbo" %%w 5 10 FW3Ast.dll >ResultsGen3D711\jumbo-%%w.csv 2>err.txt || exit /b 2
 echo jumbo %%w OK
)
for %%w in (20 1) do (
 paired.exe "legacy32" %%w 5 10 FW3Ast.dll >ResultsGen3D711\legacy32-%%w.csv 2>err.txt || exit /b 2
 echo legacy32 %%w OK
)
for %%w in (20 1) do (
 paired.exe "components" %%w 5 10 FW3Ast.dll >ResultsGen3D711\components-%%w.csv 2>err.txt || exit /b 2
 echo components %%w OK
)
for %%w in (20 1) do (
 paired.exe "drivers" %%w 5 10 FW3Ast.dll >ResultsGen3D711\drivers-%%w.csv 2>err.txt || exit /b 2
 echo drivers %%w OK
)
for %%w in (20 1) do (
 paired.exe "wow" %%w 5 10 FW3Ast.dll >ResultsGen3D711\wow-%%w.csv 2>err.txt || exit /b 2
 echo wow %%w OK
)
exit /b 0
