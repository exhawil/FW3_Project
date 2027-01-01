@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D514 || exit /b 1
for %%w in (20 1) do (
 extra.exe "nci" %%w 8 01 FW3Ast.dll >ResultsGen3D514\nci-%%w.csv 2>err.txt || exit /b 2
 echo nci %%w OK
)
for %%w in (20 1) do (
 extra.exe "samba" %%w 8 01 FW3Ast.dll >ResultsGen3D514\samba-%%w.csv 2>err.txt || exit /b 2
 echo samba %%w OK
)
for %%w in (20 1) do (
 extra.exe "osdb" %%w 8 01 FW3Ast.dll >ResultsGen3D514\osdb-%%w.csv 2>err.txt || exit /b 2
 echo osdb %%w OK
)
exit /b 0
