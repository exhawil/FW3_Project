@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D492 || exit /b 1
for %%w in (20) do (
 verify.exe "images" %%w 4 01 FW3Ast.dll >ResultsGen3D492\images-%%w.csv 2>err.txt || exit /b 2
 echo images %%w OK
)
for %%w in (20) do (
 verify.exe "holdout" %%w 4 01 FW3Ast.dll >ResultsGen3D492\holdout-%%w.csv 2>err.txt || exit /b 2
 echo holdout %%w OK
)
for %%w in (20) do (
 verify.exe "random32" %%w 4 01 FW3Ast.dll >ResultsGen3D492\random32-%%w.csv 2>err.txt || exit /b 2
 echo random32 %%w OK
)
for %%w in (20) do (
 verify.exe "walk" %%w 4 01 FW3Ast.dll >ResultsGen3D492\walk-%%w.csv 2>err.txt || exit /b 2
 echo walk %%w OK
)
for %%w in (20) do (
 verify.exe "sparse" %%w 4 01 FW3Ast.dll >ResultsGen3D492\sparse-%%w.csv 2>err.txt || exit /b 2
 echo sparse %%w OK
)
for %%w in (20) do (
 verify.exe "gray" %%w 4 01 FW3Ast.dll >ResultsGen3D492\gray-%%w.csv 2>err.txt || exit /b 2
 echo gray %%w OK
)
for %%w in (20) do (
 verify.exe "sprite" %%w 4 01 FW3Ast.dll >ResultsGen3D492\sprite-%%w.csv 2>err.txt || exit /b 2
 echo sprite %%w OK
)
for %%w in (20) do (
 verify.exe "audio" %%w 4 01 FW3Ast.dll >ResultsGen3D492\audio-%%w.csv 2>err.txt || exit /b 2
 echo audio %%w OK
)
for %%w in (20) do (
 verify.exe "index" %%w 4 01 FW3Ast.dll >ResultsGen3D492\index-%%w.csv 2>err.txt || exit /b 2
 echo index %%w OK
)
for %%w in (20) do (
 verify.exe "longwords" %%w 4 01 FW3Ast.dll >ResultsGen3D492\longwords-%%w.csv 2>err.txt || exit /b 2
 echo longwords %%w OK
)
exit /b 0
