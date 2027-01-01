@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D474 || exit /b 1
for %%w in (20) do (
 maps.exe "..\AST948Bench1231\Baseline\02-medium" %%w 4 02 FW3Ast.dll >ResultsGen3D474\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (20) do (
 maps.exe "..\AST948Bench1231\Baseline\01-easy" %%w 4 02 FW3Ast.dll >ResultsGen3D474\01-easy-%%w.csv 2>err.txt || exit /b 2
 echo 01-easy %%w OK
)
for %%w in (20) do (
 maps.exe "libraries" %%w 4 02 FW3Ast.dll >ResultsGen3D474\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
for %%w in (20) do (
 maps.exe "managed" %%w 4 02 FW3Ast.dll >ResultsGen3D474\managed-%%w.csv 2>err.txt || exit /b 2
 echo managed %%w OK
)
for %%w in (20) do (
 maps.exe "..\AST948Bench1231\Baseline\03-hard" %%w 4 02 FW3Ast.dll >ResultsGen3D474\03-hard-%%w.csv 2>err.txt || exit /b 2
 echo 03-hard %%w OK
)
for %%w in (20) do (
 maps.exe "..\AST948Bench1231\Baseline\04-random" %%w 4 02 FW3Ast.dll >ResultsGen3D474\04-random-%%w.csv 2>err.txt || exit /b 2
 echo 04-random %%w OK
)
for %%w in (20) do (
 maps.exe "drivers" %%w 4 02 FW3Ast.dll >ResultsGen3D474\drivers-%%w.csv 2>err.txt || exit /b 2
 echo drivers %%w OK
)
for %%w in (20) do (
 maps.exe "programs" %%w 4 02 FW3Ast.dll >ResultsGen3D474\programs-%%w.csv 2>err.txt || exit /b 2
 echo programs %%w OK
)
for %%w in (20) do (
 maps.exe "wow" %%w 4 02 FW3Ast.dll >ResultsGen3D474\wow-%%w.csv 2>err.txt || exit /b 2
 echo wow %%w OK
)
for %%w in (20) do (
 maps.exe "late" %%w 4 02 FW3Ast.dll >ResultsGen3D474\late-%%w.csv 2>err.txt || exit /b 2
 echo late %%w OK
)
for %%w in (20) do (
 maps.exe "nls" %%w 4 02 FW3Ast.dll >ResultsGen3D474\nls-%%w.csv 2>err.txt || exit /b 2
 echo nls %%w OK
)
for %%w in (20) do (
 maps.exe "mui" %%w 4 02 FW3Ast.dll >ResultsGen3D474\mui-%%w.csv 2>err.txt || exit /b 2
 echo mui %%w OK
)
for %%w in (20) do (
 maps.exe "rows" %%w 4 02 FW3Ast.dll >ResultsGen3D474\rows-%%w.csv 2>err.txt || exit /b 2
 echo rows %%w OK
)
for %%w in (20) do (
 maps.exe "ragged" %%w 4 02 FW3Ast.dll >ResultsGen3D474\ragged-%%w.csv 2>err.txt || exit /b 2
 echo ragged %%w OK
)
exit /b 0
