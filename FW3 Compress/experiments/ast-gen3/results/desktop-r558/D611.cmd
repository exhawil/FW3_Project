@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D611 || exit /b 1
for %%w in (20) do (
 fresh.exe "repository" %%w 6 10 FW3Ast.dll >ResultsGen3D611\repository-%%w.csv 2>err.txt || exit /b 2
 echo repository %%w OK
)
for %%w in (20) do (
 fresh.exe "jumbo" %%w 6 10 FW3Ast.dll >ResultsGen3D611\jumbo-%%w.csv 2>err.txt || exit /b 2
 echo jumbo %%w OK
)
for %%w in (20) do (
 fresh.exe "late" %%w 6 10 FW3Ast.dll >ResultsGen3D611\late-%%w.csv 2>err.txt || exit /b 2
 echo late %%w OK
)
for %%w in (20) do (
 fresh.exe "programs" %%w 6 10 FW3Ast.dll >ResultsGen3D611\programs-%%w.csv 2>err.txt || exit /b 2
 echo programs %%w OK
)
for %%w in (20) do (
 fresh.exe "drivers" %%w 6 10 FW3Ast.dll >ResultsGen3D611\drivers-%%w.csv 2>err.txt || exit /b 2
 echo drivers %%w OK
)
for %%w in (20) do (
 fresh.exe "legacy32" %%w 6 10 FW3Ast.dll >ResultsGen3D611\legacy32-%%w.csv 2>err.txt || exit /b 2
 echo legacy32 %%w OK
)
for %%w in (20) do (
 fresh.exe "wow" %%w 6 10 FW3Ast.dll >ResultsGen3D611\wow-%%w.csv 2>err.txt || exit /b 2
 echo wow %%w OK
)
for %%w in (20) do (
 fresh.exe "..\AST948Bench1231\Baseline\02-medium" %%w 6 10 FW3Ast.dll >ResultsGen3D611\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (20) do (
 fresh.exe "original" %%w 6 10 FW3Ast.dll >ResultsGen3D611\original-%%w.csv 2>err.txt || exit /b 2
 echo original %%w OK
)
for %%w in (20) do (
 fresh.exe "components" %%w 6 10 FW3Ast.dll >ResultsGen3D611\components-%%w.csv 2>err.txt || exit /b 2
 echo components %%w OK
)
for %%w in (20) do (
 fresh.exe "libraries" %%w 6 10 FW3Ast.dll >ResultsGen3D611\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
for %%w in (20) do (
 fresh.exe "managed" %%w 6 10 FW3Ast.dll >ResultsGen3D611\managed-%%w.csv 2>err.txt || exit /b 2
 echo managed %%w OK
)
exit /b 0
