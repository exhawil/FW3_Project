@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D561 || exit /b 1
for %%w in (20) do (
 trace.exe "..\AST948Bench1231\Baseline\02-medium" %%w 4 0 FW3Ast.dll >ResultsGen3D561\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (20) do (
 trace.exe "inverted" %%w 4 0 FW3Ast.dll >ResultsGen3D561\inverted-%%w.csv 2>err.txt || exit /b 2
 echo inverted %%w OK
)
for %%w in (20) do (
 trace.exe "..\AST948Bench1231\Baseline\01-easy" %%w 4 0 FW3Ast.dll >ResultsGen3D561\01-easy-%%w.csv 2>err.txt || exit /b 2
 echo 01-easy %%w OK
)
for %%w in (20) do (
 trace.exe "libraries" %%w 4 0 FW3Ast.dll >ResultsGen3D561\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
for %%w in (20) do (
 trace.exe "managed" %%w 4 0 FW3Ast.dll >ResultsGen3D561\managed-%%w.csv 2>err.txt || exit /b 2
 echo managed %%w OK
)
for %%w in (20) do (
 trace.exe "history" %%w 4 0 FW3Ast.dll >ResultsGen3D561\history-%%w.csv 2>err.txt || exit /b 2
 echo history %%w OK
)
for %%w in (20) do (
 trace.exe "..\AST948Bench1231\Baseline\03-hard" %%w 4 0 FW3Ast.dll >ResultsGen3D561\03-hard-%%w.csv 2>err.txt || exit /b 2
 echo 03-hard %%w OK
)
for %%w in (20) do (
 trace.exe "original" %%w 4 0 FW3Ast.dll >ResultsGen3D561\original-%%w.csv 2>err.txt || exit /b 2
 echo original %%w OK
)
exit /b 0
