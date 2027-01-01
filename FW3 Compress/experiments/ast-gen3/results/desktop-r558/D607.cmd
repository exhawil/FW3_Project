@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D607 || exit /b 1
for %%w in (20) do (
 fresh.exe "jumbo" %%w 8 10 FW3Ast.dll >ResultsGen3D607\jumbo-%%w.csv 2>err.txt || exit /b 2
 echo jumbo %%w OK
)
for %%w in (20) do (
 fresh.exe "repository" %%w 8 10 FW3Ast.dll >ResultsGen3D607\repository-%%w.csv 2>err.txt || exit /b 2
 echo repository %%w OK
)
exit /b 0
