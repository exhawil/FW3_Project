@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D673 || exit /b 1
for %%w in (20) do (
 newsets.exe "winexe" %%w 10 01 FW3Ast.dll >ResultsGen3D673\winexe-%%w.csv 2>err.txt || exit /b 2
 echo winexe %%w OK
)
for %%w in (20) do (
 newsets.exe "sysapps" %%w 10 01 FW3Ast.dll >ResultsGen3D673\sysapps-%%w.csv 2>err.txt || exit /b 2
 echo sysapps %%w OK
)
for %%w in (20) do (
 newsets.exe "wowexe" %%w 10 01 FW3Ast.dll >ResultsGen3D673\wowexe-%%w.csv 2>err.txt || exit /b 2
 echo wowexe %%w OK
)
exit /b 0
