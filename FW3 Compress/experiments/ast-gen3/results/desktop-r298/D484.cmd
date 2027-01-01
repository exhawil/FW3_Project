@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D484 || exit /b 1
for %%w in (20) do (
 queue.exe "wide" %%w 7 0123456 FW3Ast.dll >ResultsGen3D484\wide-%%w.csv 2>err.txt || exit /b 2
 echo wide %%w OK
)
for %%w in (20) do (
 queue.exe "inf" %%w 7 0123456 FW3Ast.dll >ResultsGen3D484\inf-%%w.csv 2>err.txt || exit /b 2
 echo inf %%w OK
)
for %%w in (20) do (
 queue.exe "mof" %%w 7 0123456 FW3Ast.dll >ResultsGen3D484\mof-%%w.csv 2>err.txt || exit /b 2
 echo mof %%w OK
)
exit /b 0
