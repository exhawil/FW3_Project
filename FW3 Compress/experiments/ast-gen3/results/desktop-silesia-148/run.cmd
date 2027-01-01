@echo off
setlocal
cd /d "%~dp0"
set "R=ResultsGen3D292"
mkdir "%R%" || exit /b 1
copy /y ..\AST1989Gate\lzbench.exe lzbench.exe >nul || exit /b 1
set "S=..\AST948Bench1231\silesia.tar"
powershell -NoProfile -Command "$ErrorActionPreference='Stop';if((Get-FileHash lzbench.exe).Hash -ne '20eebb21b2bc03bfa84a91fde4170cb5bb38d0e7b10bde0a402592b2527f58cf' -or (Get-FileHash $env:S).Hash -ne 'a667bac80089b3d04d5496772149e632f0758974b0579d743cd8d6e5e0d63eb2'){throw 'hash'}; Get-CimInstance Win32_Processor | Select-Object Name,NumberOfLogicalProcessors,LoadPercentage" > "%R%\system.txt" || exit /b 2
set "F=-x -t0,0 -i1,1 -I1 -o4 -qq -b4096"
for %%G in (1 2 3) do (
 copy /y adapt%%G.dll fw.dll >nul || exit /b 3
 lzbench.exe %F% -efw3 -T1 "..\AST948Bench1231\Baseline\02-medium\0003.bin" >"%R%\smoke%%G.txt" 2>&1
 if errorlevel 1 exit /b 4
 findstr /i "error failed failure" "%R%\smoke%%G.txt" && exit /b 5
 findstr /i "FW3" "%R%\smoke%%G.txt" || exit /b 6
)
for %%T in (1 20) do (
 if %%T==1 (call :measure 1 1) else (call :measure 20 FFFFF)
 if errorlevel 1 exit /b 7
)
exit /b 0
:measure
for %%G in (1 2 3 zstd) do (
 if not "%%G"=="zstd" (
  copy /y adapt%%G.dll fw.dll >nul || exit /b 8
  start "" /b /wait /affinity %2 lzbench.exe %F% -efw3 -T%1 "%S%" >"%R%\gen%%G-%1.csv" 2>"%R%\gen%%G-%1.err"
 ) else (
  start "" /b /wait /affinity %2 lzbench.exe %F% -ezstd,1,4 -T%1 "%S%" >"%R%\zstd-%1.csv" 2>"%R%\zstd-%1.err"
 )
 if errorlevel 1 exit /b 9
 echo finished %%G %1
)
exit /b 0
