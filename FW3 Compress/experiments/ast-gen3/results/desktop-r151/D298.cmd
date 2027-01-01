@echo off
setlocal
cd /d "%~dp0"
set "R=ResultsGen3D298"
mkdir "%R%" || exit /b 1
echo panel,workers,round,arm,raw,bytes,pack,unpack,pc,dc,input,output>"%R%\stream.csv"
for %%S in (03-hard hold 04-random 01-easy 02-medium) do (
 echo starting %%S
 start "" /b /wait /affinity FFFFF stream.exe "..\AST948Bench1231\Baseline\%%S" 20 6 >>"%R%\stream.csv" 2>>"%R%\err.txt"
 if errorlevel 1 exit /b 2
 start "" /b /wait /affinity 1 stream.exe "..\AST948Bench1231\Baseline\%%S" 1 4 >>"%R%\stream.csv" 2>>"%R%\err.txt"
 if errorlevel 1 exit /b 3
)
exit /b 0
