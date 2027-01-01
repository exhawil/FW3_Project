@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D633 || exit /b 1
for %%w in (20) do (
 strict.exe "..\AST948Bench1231\Baseline\01-easy" %%w 3 10 FW3Ast.dll >ResultsGen3D633\01-easy-%%w.csv 2>err.txt || exit /b 2
 echo 01-easy %%w OK
)
for %%w in (20) do (
 strict.exe "..\AST948Bench1231\Baseline\02-medium" %%w 3 10 FW3Ast.dll >ResultsGen3D633\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (20) do (
 strict.exe "..\AST948Bench1231\Baseline\03-hard" %%w 3 10 FW3Ast.dll >ResultsGen3D633\03-hard-%%w.csv 2>err.txt || exit /b 2
 echo 03-hard %%w OK
)
for %%w in (20) do (
 strict.exe "..\AST948Bench1231\Baseline\04-random" %%w 3 10 FW3Ast.dll >ResultsGen3D633\04-random-%%w.csv 2>err.txt || exit /b 2
 echo 04-random %%w OK
)
for %%w in (20) do (
 strict.exe "original" %%w 3 10 FW3Ast.dll >ResultsGen3D633\original-%%w.csv 2>err.txt || exit /b 2
 echo original %%w OK
)
for %%w in (20) do (
 strict.exe "libraries" %%w 3 10 FW3Ast.dll >ResultsGen3D633\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
for %%w in (20) do (
 strict.exe "managed" %%w 3 10 FW3Ast.dll >ResultsGen3D633\managed-%%w.csv 2>err.txt || exit /b 2
 echo managed %%w OK
)
for %%w in (20) do (
 strict.exe "fonts" %%w 3 10 FW3Ast.dll >ResultsGen3D633\fonts-%%w.csv 2>err.txt || exit /b 2
 echo fonts %%w OK
)
for %%w in (20) do (
 strict.exe "repository" %%w 3 10 FW3Ast.dll >ResultsGen3D633\repository-%%w.csv 2>err.txt || exit /b 2
 echo repository %%w OK
)
for %%w in (20) do (
 strict.exe "jumbo" %%w 3 10 FW3Ast.dll >ResultsGen3D633\jumbo-%%w.csv 2>err.txt || exit /b 2
 echo jumbo %%w OK
)
for %%w in (20) do (
 strict.exe "inf" %%w 3 10 FW3Ast.dll >ResultsGen3D633\inf-%%w.csv 2>err.txt || exit /b 2
 echo inf %%w OK
)
for %%w in (20) do (
 strict.exe "images" %%w 3 10 FW3Ast.dll >ResultsGen3D633\images-%%w.csv 2>err.txt || exit /b 2
 echo images %%w OK
)
exit /b 0
