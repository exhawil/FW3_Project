@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D597 || exit /b 1
for %%w in (20) do (
 owned.exe "managed" %%w 2 0123456789 FW3Ast.dll >ResultsGen3D597\managed-%%w.csv 2>err.txt || exit /b 2
 echo managed %%w OK
)
for %%w in (20) do (
 owned.exe "libraries" %%w 2 0123456789 FW3Ast.dll >ResultsGen3D597\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
for %%w in (20) do (
 owned.exe "fonts" %%w 2 0123456789 FW3Ast.dll >ResultsGen3D597\fonts-%%w.csv 2>err.txt || exit /b 2
 echo fonts %%w OK
)
for %%w in (20) do (
 owned.exe "original" %%w 2 0123456789 FW3Ast.dll >ResultsGen3D597\original-%%w.csv 2>err.txt || exit /b 2
 echo original %%w OK
)
for %%w in (20) do (
 owned.exe "..\AST948Bench1231\Baseline\02-medium" %%w 2 0123456789 FW3Ast.dll >ResultsGen3D597\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
exit /b 0
