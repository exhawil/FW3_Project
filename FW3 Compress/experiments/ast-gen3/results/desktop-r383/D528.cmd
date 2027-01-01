@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D528 || exit /b 1
for %%w in (20) do (
 scan.exe "inf" %%w 4 0645 FW3Ast.dll >ResultsGen3D528\inf-%%w.csv 2>err.txt || exit /b 2
 echo inf %%w OK
)
for %%w in (20) do (
 scan.exe "wide" %%w 4 0645 FW3Ast.dll >ResultsGen3D528\wide-%%w.csv 2>err.txt || exit /b 2
 echo wide %%w OK
)
for %%w in (20) do (
 scan.exe "mof" %%w 4 0645 FW3Ast.dll >ResultsGen3D528\mof-%%w.csv 2>err.txt || exit /b 2
 echo mof %%w OK
)
for %%w in (20) do (
 scan.exe "original" %%w 4 0645 FW3Ast.dll >ResultsGen3D528\original-%%w.csv 2>err.txt || exit /b 2
 echo original %%w OK
)
for %%w in (20) do (
 scan.exe "libraries" %%w 4 0645 FW3Ast.dll >ResultsGen3D528\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
for %%w in (20) do (
 scan.exe "..\AST948Bench1231\Baseline\01-easy" %%w 4 0645 FW3Ast.dll >ResultsGen3D528\01-easy-%%w.csv 2>err.txt || exit /b 2
 echo 01-easy %%w OK
)
for %%w in (20) do (
 scan.exe "..\AST948Bench1231\Baseline\02-medium" %%w 4 0645 FW3Ast.dll >ResultsGen3D528\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (20) do (
 scan.exe "..\AST948Bench1231\Baseline\03-hard" %%w 4 0645 FW3Ast.dll >ResultsGen3D528\03-hard-%%w.csv 2>err.txt || exit /b 2
 echo 03-hard %%w OK
)
exit /b 0
