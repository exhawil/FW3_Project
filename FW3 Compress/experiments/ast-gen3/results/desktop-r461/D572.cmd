@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D572 || exit /b 1
for %%w in (20) do (
 lead.exe "inverted" %%w 7 0654321 FW3Ast.dll >ResultsGen3D572\inverted-%%w.csv 2>err.txt || exit /b 2
 echo inverted %%w OK
)
for %%w in (20) do (
 lead.exe "shift" %%w 7 0654321 FW3Ast.dll >ResultsGen3D572\shift-%%w.csv 2>err.txt || exit /b 2
 echo shift %%w OK
)
for %%w in (20) do (
 lead.exe "zigzag" %%w 7 0654321 FW3Ast.dll >ResultsGen3D572\zigzag-%%w.csv 2>err.txt || exit /b 2
 echo zigzag %%w OK
)
exit /b 0
