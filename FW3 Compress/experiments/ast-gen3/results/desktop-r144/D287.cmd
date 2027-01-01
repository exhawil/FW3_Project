@echo off
setlocal
cd /d "%~dp0"
set "p=ResultsGen3D287"
mkdir "%p%" || exit /b 1
mix148.exe >"%p%\mix148.txt" 2>err.txt || exit /b 2
type "%p%\mix148.txt"
echo set,arm,workers,pair,iteration,bytes,pack_ms,unpack_ms,hash,raw,input,peak>"%p%\ram.csv"
for %%T in (20 1) do (
 echo %%T
 for %%A in (140 148) do sys%%A.exe %%A 0 %%T >>"%p%\ram.csv" 2>>err.txt || exit /b 3
 for %%A in (148 140) do sys%%A.exe %%A 1 %%T >>"%p%\ram.csv" 2>>err.txt || exit /b 4
)
