@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D634 || exit /b 1
for %%w in (20) do (
 compare.exe "fonts" %%w 8 10 FW3Ast.dll >ResultsGen3D634\fonts-%%w.csv 2>err.txt || exit /b 2
 echo fonts %%w OK
)
for %%w in (20) do (
 compare.exe "wow" %%w 8 10 FW3Ast.dll >ResultsGen3D634\wow-%%w.csv 2>err.txt || exit /b 2
 echo wow %%w OK
)
for %%w in (20) do (
 compare.exe "drivers" %%w 8 10 FW3Ast.dll >ResultsGen3D634\drivers-%%w.csv 2>err.txt || exit /b 2
 echo drivers %%w OK
)
for %%w in (20) do (
 compare.exe "components" %%w 8 10 FW3Ast.dll >ResultsGen3D634\components-%%w.csv 2>err.txt || exit /b 2
 echo components %%w OK
)
for %%w in (20) do (
 compare.exe "..\AST948Bench1231\Baseline\02-medium" %%w 8 10 FW3Ast.dll >ResultsGen3D634\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (20) do (
 compare.exe "original" %%w 8 10 FW3Ast.dll >ResultsGen3D634\original-%%w.csv 2>err.txt || exit /b 2
 echo original %%w OK
)
exit /b 0
