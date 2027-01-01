@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D644 || exit /b 1
for %%w in (20 8 2) do (
 fresh.exe "framework" %%w 6 01 FW3Ast.dll >ResultsGen3D644\framework-%%w.csv 2>err.txt || exit /b 2
 echo framework %%w OK
)
for %%w in (20 8 2) do (
 fresh.exe "packages" %%w 6 01 FW3Ast.dll >ResultsGen3D644\packages-%%w.csv 2>err.txt || exit /b 2
 echo packages %%w OK
)
exit /b 0
