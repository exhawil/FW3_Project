@echo off
setlocal
cd /d "%~dp0"
set "p=ResultsGen3D271"
mkdir "%p%" || exit /b 1
echo panel,workers,round,arm,bytes,ms,cycles,jobs,links,hash>"%p%\ram.csv"
for %%S in (02-medium 01-easy 03-hard 04-random) do (
    echo %%S
    for %%T in (20 1) do resident.exe "..\AST948Bench1231\Baseline\%%S" %%T 4 0 >>"%p%\ram.csv" 2>>err.txt || exit /b 2
)
