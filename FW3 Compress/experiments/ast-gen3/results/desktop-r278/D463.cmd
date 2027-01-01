@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D463 || exit /b 1
for %%w in (20 1) do (
 stress.exe "rows" %%w 2 01 FW3Ast.dll >ResultsGen3D463\rows-%%w.csv 2>err.txt || exit /b 2
 echo rows %%w OK
)
for %%w in (20 1) do (
 stress.exe "ragged" %%w 2 01 FW3Ast.dll >ResultsGen3D463\ragged-%%w.csv 2>err.txt || exit /b 2
 echo ragged %%w OK
)
for %%w in (20 1) do (
 stress.exe "mui" %%w 2 01 FW3Ast.dll >ResultsGen3D463\mui-%%w.csv 2>err.txt || exit /b 2
 echo mui %%w OK
)
for %%w in (20 1) do (
 stress.exe "nls" %%w 2 01 FW3Ast.dll >ResultsGen3D463\nls-%%w.csv 2>err.txt || exit /b 2
 echo nls %%w OK
)
exit /b 0
