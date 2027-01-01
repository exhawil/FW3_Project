@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D518 || exit /b 1
for %%w in (20) do (
 empty.exe "osdb" %%w 9 021 FW3Ast.dll >ResultsGen3D518\osdb-%%w.csv 2>err.txt || exit /b 2
 echo osdb %%w OK
)
for %%w in (20) do (
 empty.exe "samba" %%w 9 021 FW3Ast.dll >ResultsGen3D518\samba-%%w.csv 2>err.txt || exit /b 2
 echo samba %%w OK
)
for %%w in (20) do (
 empty.exe "nci" %%w 9 021 FW3Ast.dll >ResultsGen3D518\nci-%%w.csv 2>err.txt || exit /b 2
 echo nci %%w OK
)
for %%w in (20) do (
 empty.exe "webster" %%w 9 021 FW3Ast.dll >ResultsGen3D518\webster-%%w.csv 2>err.txt || exit /b 2
 echo webster %%w OK
)
for %%w in (20) do (
 empty.exe "inf" %%w 9 021 FW3Ast.dll >ResultsGen3D518\inf-%%w.csv 2>err.txt || exit /b 2
 echo inf %%w OK
)
for %%w in (20) do (
 empty.exe "wide" %%w 9 021 FW3Ast.dll >ResultsGen3D518\wide-%%w.csv 2>err.txt || exit /b 2
 echo wide %%w OK
)
for %%w in (20) do (
 empty.exe "eng" %%w 9 021 FW3Ast.dll >ResultsGen3D518\eng-%%w.csv 2>err.txt || exit /b 2
 echo eng %%w OK
)
for %%w in (20) do (
 empty.exe "mof" %%w 9 021 FW3Ast.dll >ResultsGen3D518\mof-%%w.csv 2>err.txt || exit /b 2
 echo mof %%w OK
)
for %%w in (20) do (
 empty.exe "unseen" %%w 9 021 FW3Ast.dll >ResultsGen3D518\unseen-%%w.csv 2>err.txt || exit /b 2
 echo unseen %%w OK
)
exit /b 0
