@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D512 || exit /b 1
for %%w in (20) do (
 even.exe "webster" %%w 12 01 FW3Ast.dll >ResultsGen3D512\webster-%%w.csv 2>err.txt || exit /b 2
 echo webster %%w OK
)
for %%w in (20) do (
 even.exe "dickens" %%w 12 01 FW3Ast.dll >ResultsGen3D512\dickens-%%w.csv 2>err.txt || exit /b 2
 echo dickens %%w OK
)
for %%w in (20) do (
 even.exe "reymont" %%w 12 01 FW3Ast.dll >ResultsGen3D512\reymont-%%w.csv 2>err.txt || exit /b 2
 echo reymont %%w OK
)
for %%w in (20) do (
 even.exe "xml" %%w 12 01 FW3Ast.dll >ResultsGen3D512\xml-%%w.csv 2>err.txt || exit /b 2
 echo xml %%w OK
)
for %%w in (20) do (
 even.exe "original" %%w 12 01 FW3Ast.dll >ResultsGen3D512\original-%%w.csv 2>err.txt || exit /b 2
 echo original %%w OK
)
exit /b 0
