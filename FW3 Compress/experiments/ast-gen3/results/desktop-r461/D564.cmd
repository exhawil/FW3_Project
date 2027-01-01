@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D564 || exit /b 1
for %%w in (20) do (
 early.exe "inverted" %%w 4 07431562 FW3Ast.dll >ResultsGen3D564\inverted-%%w.csv 2>err.txt || exit /b 2
 echo inverted %%w OK
)
for %%w in (20) do (
 early.exe "..\AST948Bench1231\Baseline\02-medium" %%w 4 07431562 FW3Ast.dll >ResultsGen3D564\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (20) do (
 early.exe "original" %%w 4 07431562 FW3Ast.dll >ResultsGen3D564\original-%%w.csv 2>err.txt || exit /b 2
 echo original %%w OK
)
for %%w in (20) do (
 early.exe "libraries" %%w 4 07431562 FW3Ast.dll >ResultsGen3D564\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
for %%w in (20) do (
 early.exe "..\AST948Bench1231\Baseline\03-hard" %%w 4 07431562 FW3Ast.dll >ResultsGen3D564\03-hard-%%w.csv 2>err.txt || exit /b 2
 echo 03-hard %%w OK
)
exit /b 0
