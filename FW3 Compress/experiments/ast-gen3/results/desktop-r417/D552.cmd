@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D552 || exit /b 1
for %%w in (20) do (
 selected.exe "..\AST948Bench1231\Baseline\02-medium" %%w 8 01 FW3Ast.dll >ResultsGen3D552\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (20) do (
 selected.exe "inverted" %%w 8 01 FW3Ast.dll >ResultsGen3D552\inverted-%%w.csv 2>err.txt || exit /b 2
 echo inverted %%w OK
)
for %%w in (20) do (
 selected.exe "rotated" %%w 8 01 FW3Ast.dll >ResultsGen3D552\rotated-%%w.csv 2>err.txt || exit /b 2
 echo rotated %%w OK
)
for %%w in (20) do (
 selected.exe "history" %%w 8 01 FW3Ast.dll >ResultsGen3D552\history-%%w.csv 2>err.txt || exit /b 2
 echo history %%w OK
)
for %%w in (20) do (
 selected.exe "split" %%w 8 01 FW3Ast.dll >ResultsGen3D552\split-%%w.csv 2>err.txt || exit /b 2
 echo split %%w OK
)
for %%w in (20) do (
 selected.exe "libraries" %%w 8 01 FW3Ast.dll >ResultsGen3D552\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
for %%w in (20) do (
 selected.exe "managed" %%w 8 01 FW3Ast.dll >ResultsGen3D552\managed-%%w.csv 2>err.txt || exit /b 2
 echo managed %%w OK
)
exit /b 0
