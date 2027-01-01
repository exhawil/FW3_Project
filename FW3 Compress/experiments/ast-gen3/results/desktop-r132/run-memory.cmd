@echo off
setlocal
cd /d "%~dp0"
set "p=ResultsGen3D269"
mkdir "%p%" || exit /b 1
echo set,arm,workers,pair,iteration,bytes,pack_ms,unpack_ms,hash>"%p%\ram.csv"
for %%S in (01-easy 02-medium 03-hard 04-random) do (
    echo %%S
    for %%T in (20 1) do (
        for %%A in (127 134) do mem%%A.exe "..\AST948Bench1231\Baseline\%%S" %%T 0 4 %%A >>"%p%\ram.csv" 2>>err.txt || exit /b 2
        for %%A in (134 127) do mem%%A.exe "..\AST948Bench1231\Baseline\%%S" %%T 1 4 %%A >>"%p%\ram.csv" 2>>err.txt || exit /b 3
    )
)
