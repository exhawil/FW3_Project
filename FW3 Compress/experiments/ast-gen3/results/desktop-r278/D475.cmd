@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D475 || exit /b 1
for %%w in (20 1) do (
 suite.exe "random32" %%w 3 02 FW3Ast.dll >ResultsGen3D475\random32-%%w.csv 2>err.txt || exit /b 2
 echo random32 %%w OK
)
for %%w in (20 1) do (
 suite.exe "walk" %%w 3 02 FW3Ast.dll >ResultsGen3D475\walk-%%w.csv 2>err.txt || exit /b 2
 echo walk %%w OK
)
for %%w in (20 1) do (
 suite.exe "sparse" %%w 3 02 FW3Ast.dll >ResultsGen3D475\sparse-%%w.csv 2>err.txt || exit /b 2
 echo sparse %%w OK
)
for %%w in (20 1) do (
 suite.exe "gray" %%w 3 02 FW3Ast.dll >ResultsGen3D475\gray-%%w.csv 2>err.txt || exit /b 2
 echo gray %%w OK
)
for %%w in (20 1) do (
 suite.exe "sprite" %%w 3 02 FW3Ast.dll >ResultsGen3D475\sprite-%%w.csv 2>err.txt || exit /b 2
 echo sprite %%w OK
)
for %%w in (20 1) do (
 suite.exe "audio" %%w 3 02 FW3Ast.dll >ResultsGen3D475\audio-%%w.csv 2>err.txt || exit /b 2
 echo audio %%w OK
)
for %%w in (20 1) do (
 suite.exe "index" %%w 3 02 FW3Ast.dll >ResultsGen3D475\index-%%w.csv 2>err.txt || exit /b 2
 echo index %%w OK
)
exit /b 0
