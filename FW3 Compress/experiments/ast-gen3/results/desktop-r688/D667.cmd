@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D667 || exit /b 1
for %%w in (20) do (
 command.exe "..\AST948Bench1231\Baseline\02-medium" %%w 6 0123456 FW3Ast.dll >ResultsGen3D667\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (20) do (
 command.exe "repository" %%w 6 0123456 FW3Ast.dll >ResultsGen3D667\repository-%%w.csv 2>err.txt || exit /b 2
 echo repository %%w OK
)
for %%w in (20) do (
 command.exe "libraries" %%w 6 0123456 FW3Ast.dll >ResultsGen3D667\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
for %%w in (20) do (
 command.exe "managed" %%w 6 0123456 FW3Ast.dll >ResultsGen3D667\managed-%%w.csv 2>err.txt || exit /b 2
 echo managed %%w OK
)
for %%w in (20) do (
 command.exe "fonts" %%w 6 0123456 FW3Ast.dll >ResultsGen3D667\fonts-%%w.csv 2>err.txt || exit /b 2
 echo fonts %%w OK
)
for %%w in (20) do (
 command.exe "original" %%w 6 0123456 FW3Ast.dll >ResultsGen3D667\original-%%w.csv 2>err.txt || exit /b 2
 echo original %%w OK
)
exit /b 0
