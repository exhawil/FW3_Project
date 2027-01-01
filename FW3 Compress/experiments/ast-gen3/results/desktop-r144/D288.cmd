@echo off
setlocal
cd /d "%~dp0"
set "p=ResultsGen3D288"
mkdir "%p%" || exit /b 1
check149.exe >"%p%\check149.txt" 2>err.txt || exit /b 2
mix149.exe >"%p%\mix149.txt" 2>>err.txt || exit /b 3
type "%p%\mix149.txt"
echo set,arm,workers,pair,iteration,bytes,pack_ms,unpack_ms,hash>"%p%\ram.csv"
for %%S in (03-hard 04-random) do (
 echo %%S
 for %%A in (140 148 149) do mem%%A.exe "..\AST948Bench1231\Baseline\%%S" 1 0 6 %%A >>"%p%\ram.csv" 2>>err.txt || exit /b 4
 for %%A in (149 148 140) do mem%%A.exe "..\AST948Bench1231\Baseline\%%S" 1 1 6 %%A >>"%p%\ram.csv" 2>>err.txt || exit /b 5
)
echo set,arm,workers,pair,iteration,bytes,pack_ms,unpack_ms,hash,raw,input,peak>"%p%\sys.csv"
echo system
for %%A in (140 148 149) do sys%%A.exe %%A 0 1 >>"%p%\sys.csv" 2>>err.txt || exit /b 6
for %%A in (149 148 140) do sys%%A.exe %%A 1 1 >>"%p%\sys.csv" 2>>err.txt || exit /b 7
