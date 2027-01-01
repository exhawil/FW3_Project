@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D595 || exit /b 1
for %%w in (20) do (
 survey.exe "libraries" %%w 1 012345678 FW3Ast.dll >ResultsGen3D595\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
for %%w in (20) do (
 survey.exe "managed" %%w 1 012345678 FW3Ast.dll >ResultsGen3D595\managed-%%w.csv 2>err.txt || exit /b 2
 echo managed %%w OK
)
for %%w in (20) do (
 survey.exe "programs" %%w 1 012345678 FW3Ast.dll >ResultsGen3D595\programs-%%w.csv 2>err.txt || exit /b 2
 echo programs %%w OK
)
for %%w in (20) do (
 survey.exe "fonts" %%w 1 012345678 FW3Ast.dll >ResultsGen3D595\fonts-%%w.csv 2>err.txt || exit /b 2
 echo fonts %%w OK
)
for %%w in (20) do (
 survey.exe "inf" %%w 1 012345678 FW3Ast.dll >ResultsGen3D595\inf-%%w.csv 2>err.txt || exit /b 2
 echo inf %%w OK
)
for %%w in (20) do (
 survey.exe "original" %%w 1 012345678 FW3Ast.dll >ResultsGen3D595\original-%%w.csv 2>err.txt || exit /b 2
 echo original %%w OK
)
for %%w in (20) do (
 survey.exe "..\AST948Bench1231\Baseline\02-medium" %%w 1 012345678 FW3Ast.dll >ResultsGen3D595\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
exit /b 0
