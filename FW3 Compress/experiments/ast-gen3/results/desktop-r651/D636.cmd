@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D636 || exit /b 1
for %%w in (20) do (
 trace.exe "original" %%w 4 80 FW3Ast.dll >ResultsGen3D636\original-%%w.csv 2>err.txt || exit /b 2
 echo original %%w OK
)
for %%w in (20) do (
 trace.exe "..\AST948Bench1231\Baseline\01-easy" %%w 4 80 FW3Ast.dll >ResultsGen3D636\01-easy-%%w.csv 2>err.txt || exit /b 2
 echo 01-easy %%w OK
)
for %%w in (20) do (
 trace.exe "..\AST948Bench1231\Baseline\02-medium" %%w 4 80 FW3Ast.dll >ResultsGen3D636\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (20) do (
 trace.exe "..\AST948Bench1231\Baseline\03-hard" %%w 4 80 FW3Ast.dll >ResultsGen3D636\03-hard-%%w.csv 2>err.txt || exit /b 2
 echo 03-hard %%w OK
)
for %%w in (20) do (
 trace.exe "..\AST948Bench1231\Baseline\04-random" %%w 4 80 FW3Ast.dll >ResultsGen3D636\04-random-%%w.csv 2>err.txt || exit /b 2
 echo 04-random %%w OK
)
for %%w in (20) do (
 trace.exe "libraries" %%w 4 80 FW3Ast.dll >ResultsGen3D636\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
for %%w in (20) do (
 trace.exe "fonts" %%w 4 80 FW3Ast.dll >ResultsGen3D636\fonts-%%w.csv 2>err.txt || exit /b 2
 echo fonts %%w OK
)
for %%w in (20) do (
 trace.exe "managed" %%w 4 80 FW3Ast.dll >ResultsGen3D636\managed-%%w.csv 2>err.txt || exit /b 2
 echo managed %%w OK
)
exit /b 0
