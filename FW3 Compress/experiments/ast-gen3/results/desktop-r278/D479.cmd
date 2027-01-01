@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D479 || exit /b 1
for %%w in (20) do (
 candidate.exe "late" %%w 6 10 FW3Ast.dll >ResultsGen3D479\late-%%w.csv 2>err.txt || exit /b 2
 echo late %%w OK
)
for %%w in (20) do (
 candidate.exe "wow" %%w 6 10 FW3Ast.dll >ResultsGen3D479\wow-%%w.csv 2>err.txt || exit /b 2
 echo wow %%w OK
)
for %%w in (20) do (
 candidate.exe "drivers" %%w 6 10 FW3Ast.dll >ResultsGen3D479\drivers-%%w.csv 2>err.txt || exit /b 2
 echo drivers %%w OK
)
for %%w in (20) do (
 candidate.exe "programs" %%w 6 10 FW3Ast.dll >ResultsGen3D479\programs-%%w.csv 2>err.txt || exit /b 2
 echo programs %%w OK
)
for %%w in (20) do (
 candidate.exe "managed" %%w 6 10 FW3Ast.dll >ResultsGen3D479\managed-%%w.csv 2>err.txt || exit /b 2
 echo managed %%w OK
)
for %%w in (20) do (
 candidate.exe "..\AST948Bench1231\Baseline\04-random" %%w 6 10 FW3Ast.dll >ResultsGen3D479\04-random-%%w.csv 2>err.txt || exit /b 2
 echo 04-random %%w OK
)
for %%w in (20) do (
 candidate.exe "..\AST948Bench1231\Baseline\03-hard" %%w 6 10 FW3Ast.dll >ResultsGen3D479\03-hard-%%w.csv 2>err.txt || exit /b 2
 echo 03-hard %%w OK
)
for %%w in (20) do (
 candidate.exe "libraries" %%w 6 10 FW3Ast.dll >ResultsGen3D479\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
for %%w in (20) do (
 candidate.exe "..\AST948Bench1231\Baseline\01-easy" %%w 6 10 FW3Ast.dll >ResultsGen3D479\01-easy-%%w.csv 2>err.txt || exit /b 2
 echo 01-easy %%w OK
)
for %%w in (20) do (
 candidate.exe "..\AST948Bench1231\Baseline\02-medium" %%w 6 10 FW3Ast.dll >ResultsGen3D479\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (20) do (
 candidate.exe "nls" %%w 6 10 FW3Ast.dll >ResultsGen3D479\nls-%%w.csv 2>err.txt || exit /b 2
 echo nls %%w OK
)
for %%w in (20) do (
 candidate.exe "mui" %%w 6 10 FW3Ast.dll >ResultsGen3D479\mui-%%w.csv 2>err.txt || exit /b 2
 echo mui %%w OK
)
for %%w in (20) do (
 candidate.exe "ragged" %%w 6 10 FW3Ast.dll >ResultsGen3D479\ragged-%%w.csv 2>err.txt || exit /b 2
 echo ragged %%w OK
)
for %%w in (20) do (
 candidate.exe "rows" %%w 6 10 FW3Ast.dll >ResultsGen3D479\rows-%%w.csv 2>err.txt || exit /b 2
 echo rows %%w OK
)
exit /b 0
