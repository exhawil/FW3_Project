@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D590 || exit /b 1
for %%w in (20) do (
 chosen.exe "..\AST948Bench1231\Baseline\01-easy" %%w 4 10 FW3Ast.dll >ResultsGen3D590\01-easy-%%w.csv 2>err.txt || exit /b 2
 echo 01-easy %%w OK
)
for %%w in (20) do (
 chosen.exe "..\AST948Bench1231\Baseline\02-medium" %%w 4 10 FW3Ast.dll >ResultsGen3D590\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (20) do (
 chosen.exe "..\AST948Bench1231\Baseline\03-hard" %%w 4 10 FW3Ast.dll >ResultsGen3D590\03-hard-%%w.csv 2>err.txt || exit /b 2
 echo 03-hard %%w OK
)
for %%w in (20) do (
 chosen.exe "..\AST948Bench1231\Baseline\04-random" %%w 4 10 FW3Ast.dll >ResultsGen3D590\04-random-%%w.csv 2>err.txt || exit /b 2
 echo 04-random %%w OK
)
for %%w in (20) do (
 chosen.exe "original" %%w 4 10 FW3Ast.dll >ResultsGen3D590\original-%%w.csv 2>err.txt || exit /b 2
 echo original %%w OK
)
for %%w in (20) do (
 chosen.exe "programs" %%w 4 10 FW3Ast.dll >ResultsGen3D590\programs-%%w.csv 2>err.txt || exit /b 2
 echo programs %%w OK
)
for %%w in (20) do (
 chosen.exe "fonts" %%w 4 10 FW3Ast.dll >ResultsGen3D590\fonts-%%w.csv 2>err.txt || exit /b 2
 echo fonts %%w OK
)
for %%w in (20) do (
 chosen.exe "libraries" %%w 4 10 FW3Ast.dll >ResultsGen3D590\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
for %%w in (20) do (
 chosen.exe "inf" %%w 4 10 FW3Ast.dll >ResultsGen3D590\inf-%%w.csv 2>err.txt || exit /b 2
 echo inf %%w OK
)
for %%w in (20) do (
 chosen.exe "wide" %%w 4 10 FW3Ast.dll >ResultsGen3D590\wide-%%w.csv 2>err.txt || exit /b 2
 echo wide %%w OK
)
for %%w in (20) do (
 chosen.exe "managed" %%w 4 10 FW3Ast.dll >ResultsGen3D590\managed-%%w.csv 2>err.txt || exit /b 2
 echo managed %%w OK
)
for %%w in (20) do (
 chosen.exe "drivers" %%w 4 10 FW3Ast.dll >ResultsGen3D590\drivers-%%w.csv 2>err.txt || exit /b 2
 echo drivers %%w OK
)
exit /b 0
