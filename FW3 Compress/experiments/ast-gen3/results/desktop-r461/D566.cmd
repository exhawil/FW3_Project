@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D566 || exit /b 1
for %%w in (20) do (
 signal.exe "original" %%w 4 07654321 FW3Ast.dll >ResultsGen3D566\original-%%w.csv 2>err.txt || exit /b 2
 echo original %%w OK
)
for %%w in (20) do (
 signal.exe "programs" %%w 4 07654321 FW3Ast.dll >ResultsGen3D566\programs-%%w.csv 2>err.txt || exit /b 2
 echo programs %%w OK
)
for %%w in (20) do (
 signal.exe "fonts" %%w 4 07654321 FW3Ast.dll >ResultsGen3D566\fonts-%%w.csv 2>err.txt || exit /b 2
 echo fonts %%w OK
)
for %%w in (20) do (
 signal.exe "images" %%w 4 07654321 FW3Ast.dll >ResultsGen3D566\images-%%w.csv 2>err.txt || exit /b 2
 echo images %%w OK
)
for %%w in (20) do (
 signal.exe "holdout" %%w 4 07654321 FW3Ast.dll >ResultsGen3D566\holdout-%%w.csv 2>err.txt || exit /b 2
 echo holdout %%w OK
)
for %%w in (20) do (
 signal.exe "inverted" %%w 4 07654321 FW3Ast.dll >ResultsGen3D566\inverted-%%w.csv 2>err.txt || exit /b 2
 echo inverted %%w OK
)
for %%w in (20) do (
 signal.exe "..\AST948Bench1231\Baseline\02-medium" %%w 4 07654321 FW3Ast.dll >ResultsGen3D566\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
exit /b 0
