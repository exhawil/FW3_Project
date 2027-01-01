@echo off
setlocal
cd /d "%~dp0"
set "R=ResultsGen3D293"
mkdir "%R%" || exit /b 1
echo panel,workers,reverse,round,arm,block,profile,kind,bytes,skip,probe,inner,wrap,move,unpack,outer,packms,restorems,packcycles,restorecycles>"%R%\raw.csv"
for %%R in (0 1) do for %%S in (02-medium 01-easy 03-hard 04-random) do (
 echo starting %%R %%S
 start "" /b /wait /affinity FFFFF bench.exe "..\AST948Bench1231\Baseline\%%S" 20 3 %%R >>"%R%\raw.csv" 2>>"%R%\err.txt"
 if errorlevel 1 exit /b 2
 start "" /b /wait /affinity 1 bench.exe "..\AST948Bench1231\Baseline\%%S" 1 2 %%R >>"%R%\raw.csv" 2>>"%R%\err.txt"
 if errorlevel 1 exit /b 3
)
exit /b 0
