@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D466 || exit /b 1
for %%w in (20 1) do (
 lane.exe "rows" %%w 4 10 FW3Ast.dll >ResultsGen3D466\rows-%%w.csv 2>err.txt || exit /b 2
 echo rows %%w OK
)
for %%w in (20 1) do (
 lane.exe "ragged" %%w 4 10 FW3Ast.dll >ResultsGen3D466\ragged-%%w.csv 2>err.txt || exit /b 2
 echo ragged %%w OK
)
for %%w in (20 1) do (
 lane.exe "mui" %%w 4 10 FW3Ast.dll >ResultsGen3D466\mui-%%w.csv 2>err.txt || exit /b 2
 echo mui %%w OK
)
for %%w in (20 1) do (
 lane.exe "nls" %%w 4 10 FW3Ast.dll >ResultsGen3D466\nls-%%w.csv 2>err.txt || exit /b 2
 echo nls %%w OK
)
exit /b 0
