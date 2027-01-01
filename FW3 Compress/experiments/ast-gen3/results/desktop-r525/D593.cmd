@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D593 || exit /b 1
for %%w in (1 20) do (
 cross.exe "middle" %%w 1 01 FW3Ast.dll >ResultsGen3D593\middle-%%w.csv 2>err.txt || exit /b 2
 echo middle %%w OK
)
for %%w in (1 20) do (
 cross.exe "walk" %%w 1 01 FW3Ast.dll >ResultsGen3D593\walk-%%w.csv 2>err.txt || exit /b 2
 echo walk %%w OK
)
for %%w in (1 20) do (
 cross.exe "near" %%w 1 01 FW3Ast.dll >ResultsGen3D593\near-%%w.csv 2>err.txt || exit /b 2
 echo near %%w OK
)
for %%w in (1 20) do (
 cross.exe "sprite" %%w 1 01 FW3Ast.dll >ResultsGen3D593\sprite-%%w.csv 2>err.txt || exit /b 2
 echo sprite %%w OK
)
exit /b 0
