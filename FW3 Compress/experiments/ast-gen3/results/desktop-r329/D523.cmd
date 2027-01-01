@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D523 || exit /b 1
for %%w in (20 1) do (
 switch.exe "inf" %%w 2 10 FW3Ast.dll >ResultsGen3D523\inf-%%w.csv 2>err.txt || exit /b 2
 echo inf %%w OK
)
for %%w in (20 1) do (
 switch.exe "wide" %%w 2 10 FW3Ast.dll >ResultsGen3D523\wide-%%w.csv 2>err.txt || exit /b 2
 echo wide %%w OK
)
for %%w in (20 1) do (
 switch.exe "webster" %%w 2 10 FW3Ast.dll >ResultsGen3D523\webster-%%w.csv 2>err.txt || exit /b 2
 echo webster %%w OK
)
for %%w in (20 1) do (
 switch.exe "osdb" %%w 2 10 FW3Ast.dll >ResultsGen3D523\osdb-%%w.csv 2>err.txt || exit /b 2
 echo osdb %%w OK
)
for %%w in (20 1) do (
 switch.exe "longwords" %%w 2 10 FW3Ast.dll >ResultsGen3D523\longwords-%%w.csv 2>err.txt || exit /b 2
 echo longwords %%w OK
)
exit /b 0
