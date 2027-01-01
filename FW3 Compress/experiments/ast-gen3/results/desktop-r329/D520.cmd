@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D520 || exit /b 1
for %%w in (20 1) do (
 selected.exe "osdb" %%w 8 10 FW3Ast.dll >ResultsGen3D520\osdb-%%w.csv 2>err.txt || exit /b 2
 echo osdb %%w OK
)
for %%w in (20 1) do (
 selected.exe "nci" %%w 8 10 FW3Ast.dll >ResultsGen3D520\nci-%%w.csv 2>err.txt || exit /b 2
 echo nci %%w OK
)
for %%w in (20 1) do (
 selected.exe "webster" %%w 8 10 FW3Ast.dll >ResultsGen3D520\webster-%%w.csv 2>err.txt || exit /b 2
 echo webster %%w OK
)
for %%w in (20 1) do (
 selected.exe "samba" %%w 8 10 FW3Ast.dll >ResultsGen3D520\samba-%%w.csv 2>err.txt || exit /b 2
 echo samba %%w OK
)
for %%w in (20 1) do (
 selected.exe "xml" %%w 8 10 FW3Ast.dll >ResultsGen3D520\xml-%%w.csv 2>err.txt || exit /b 2
 echo xml %%w OK
)
for %%w in (20 1) do (
 selected.exe "reymont" %%w 8 10 FW3Ast.dll >ResultsGen3D520\reymont-%%w.csv 2>err.txt || exit /b 2
 echo reymont %%w OK
)
for %%w in (20 1) do (
 selected.exe "dickens" %%w 8 10 FW3Ast.dll >ResultsGen3D520\dickens-%%w.csv 2>err.txt || exit /b 2
 echo dickens %%w OK
)
for %%w in (20 1) do (
 selected.exe "original" %%w 8 10 FW3Ast.dll >ResultsGen3D520\original-%%w.csv 2>err.txt || exit /b 2
 echo original %%w OK
)
exit /b 0
