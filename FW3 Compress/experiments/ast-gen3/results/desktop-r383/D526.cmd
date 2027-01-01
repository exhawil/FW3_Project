@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D526 || exit /b 1
for %%w in (20) do (
 survey.exe "inf" %%w 1 0 FW3Ast.dll >ResultsGen3D526\inf-%%w.csv 2>err.txt || exit /b 2
 echo inf %%w OK
)
for %%w in (20) do (
 survey.exe "wide" %%w 1 0 FW3Ast.dll >ResultsGen3D526\wide-%%w.csv 2>err.txt || exit /b 2
 echo wide %%w OK
)
for %%w in (20) do (
 survey.exe "mof" %%w 1 0 FW3Ast.dll >ResultsGen3D526\mof-%%w.csv 2>err.txt || exit /b 2
 echo mof %%w OK
)
for %%w in (20) do (
 survey.exe "original" %%w 1 0 FW3Ast.dll >ResultsGen3D526\original-%%w.csv 2>err.txt || exit /b 2
 echo original %%w OK
)
for %%w in (20) do (
 survey.exe "libraries" %%w 1 0 FW3Ast.dll >ResultsGen3D526\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
for %%w in (20) do (
 survey.exe "managed" %%w 1 0 FW3Ast.dll >ResultsGen3D526\managed-%%w.csv 2>err.txt || exit /b 2
 echo managed %%w OK
)
for %%w in (20) do (
 survey.exe "programs" %%w 1 0 FW3Ast.dll >ResultsGen3D526\programs-%%w.csv 2>err.txt || exit /b 2
 echo programs %%w OK
)
for %%w in (20) do (
 survey.exe "drivers" %%w 1 0 FW3Ast.dll >ResultsGen3D526\drivers-%%w.csv 2>err.txt || exit /b 2
 echo drivers %%w OK
)
for %%w in (20) do (
 survey.exe "..\AST948Bench1231\Baseline\01-easy" %%w 1 0 FW3Ast.dll >ResultsGen3D526\01-easy-%%w.csv 2>err.txt || exit /b 2
 echo 01-easy %%w OK
)
for %%w in (20) do (
 survey.exe "..\AST948Bench1231\Baseline\02-medium" %%w 1 0 FW3Ast.dll >ResultsGen3D526\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (20) do (
 survey.exe "..\AST948Bench1231\Baseline\03-hard" %%w 1 0 FW3Ast.dll >ResultsGen3D526\03-hard-%%w.csv 2>err.txt || exit /b 2
 echo 03-hard %%w OK
)
for %%w in (20) do (
 survey.exe "..\AST948Bench1231\Baseline\04-random" %%w 1 0 FW3Ast.dll >ResultsGen3D526\04-random-%%w.csv 2>err.txt || exit /b 2
 echo 04-random %%w OK
)
exit /b 0
