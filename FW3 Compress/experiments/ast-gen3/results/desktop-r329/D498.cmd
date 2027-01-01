@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D498 || exit /b 1
for %%w in (20) do (
 tier.exe "wide" %%w 10 0987654321 FW3Ast.dll >ResultsGen3D498\wide-%%w.csv 2>err.txt || exit /b 2
 echo wide %%w OK
)
for %%w in (20) do (
 tier.exe "inf" %%w 10 0987654321 FW3Ast.dll >ResultsGen3D498\inf-%%w.csv 2>err.txt || exit /b 2
 echo inf %%w OK
)
exit /b 0
