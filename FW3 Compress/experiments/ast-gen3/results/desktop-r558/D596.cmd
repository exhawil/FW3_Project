@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D596 || exit /b 1
for %%w in (20) do (
 fast.exe "libraries" %%w 1 0123456789 FW3Ast.dll >ResultsGen3D596\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
for %%w in (20) do (
 fast.exe "managed" %%w 1 0123456789 FW3Ast.dll >ResultsGen3D596\managed-%%w.csv 2>err.txt || exit /b 2
 echo managed %%w OK
)
for %%w in (20) do (
 fast.exe "programs" %%w 1 0123456789 FW3Ast.dll >ResultsGen3D596\programs-%%w.csv 2>err.txt || exit /b 2
 echo programs %%w OK
)
for %%w in (20) do (
 fast.exe "fonts" %%w 1 0123456789 FW3Ast.dll >ResultsGen3D596\fonts-%%w.csv 2>err.txt || exit /b 2
 echo fonts %%w OK
)
for %%w in (20) do (
 fast.exe "inf" %%w 1 0123456789 FW3Ast.dll >ResultsGen3D596\inf-%%w.csv 2>err.txt || exit /b 2
 echo inf %%w OK
)
for %%w in (20) do (
 fast.exe "original" %%w 1 0123456789 FW3Ast.dll >ResultsGen3D596\original-%%w.csv 2>err.txt || exit /b 2
 echo original %%w OK
)
for %%w in (20) do (
 fast.exe "..\AST948Bench1231\Baseline\02-medium" %%w 1 0123456789 FW3Ast.dll >ResultsGen3D596\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
exit /b 0
