@echo off
setlocal
cd /d "%~dp0"
set "p=ResultsGen3D286"
mkdir "%p%" || exit /b 1
for %%A in (148 140) do check%%A.exe >"%p%\check%%A.txt" 2>>err.txt || exit /b 4
echo set,arm,workers,pair,iteration,bytes,pack_ms,unpack_ms,hash>"%p%\ram.csv"
for %%S in (03-hard 04-random 01-easy 02-medium) do (
 echo %%S
 for %%T in (1 20) do (
  for %%A in (148 140) do mem%%A.exe "..\AST948Bench1231\Baseline\%%S" %%T 0 5 %%A >>"%p%\ram.csv" 2>>err.txt || exit /b 2
  for %%A in (140 148) do mem%%A.exe "..\AST948Bench1231\Baseline\%%S" %%T 1 5 %%A >>"%p%\ram.csv" 2>>err.txt || exit /b 3
 )
)
