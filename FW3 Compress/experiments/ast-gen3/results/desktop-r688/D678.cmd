@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D678 || exit /b 1
for %%w in (20) do (
 newsets.exe "sysapps" %%w 16 10 FW3Ast.dll >ResultsGen3D678\sysapps-%%w.csv 2>err.txt || exit /b 2
 echo sysapps %%w OK
)
for %%w in (20) do (
 newsets.exe "winexe" %%w 16 10 FW3Ast.dll >ResultsGen3D678\winexe-%%w.csv 2>err.txt || exit /b 2
 echo winexe %%w OK
)
for %%w in (20) do (
 newsets.exe "wowexe" %%w 16 10 FW3Ast.dll >ResultsGen3D678\wowexe-%%w.csv 2>err.txt || exit /b 2
 echo wowexe %%w OK
)
exit /b 0
