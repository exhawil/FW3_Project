@echo off
setlocal
cd /d "%~dp0"
call "%ProgramFiles(x86)%\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
if "%1"=="read" (
  cl /nologo /std:c++20 /O2 /EHsc /W4 /utf-8 /MT /DG4_REFERENCE read.cpp /Fe:g4read.exe >read.log 2>&1
  if errorlevel 1 (type read.log & exit /b 2)
  echo READER
  exit /b 0
)
if "%1"=="reader" (
  cl /nologo /std:c++20 /O2 /EHsc /W4 /utf-8 /MT /DG4_REFERENCE /DG4_WINDOW=12 read.cpp /Fe:g4read.exe >read.log 2>&1
  if errorlevel 1 (type read.log & exit /b 2)
  echo READER
  exit /b 0
)
set "program="
for %%i in ("" lab cpu) do if "%~1"=="%%~i" set "program=lab"
if "%1"=="verify" (
  cl /nologo /std:c++20 /O2 /EHsc /W4 /utf-8 /MD /fsanitize=address /DG4_RECIP /DG4_WINDOW=12 verify.cpp /Fe:verify.exe /link /STACK:8388608 >verify.log 2>&1
  if errorlevel 1 (type verify.log & exit /b 2)
  verify.exe
  if errorlevel 1 exit /b 4
  exit /b 0
)
set "sources=finder.cu bench.cpp"
if "%1"=="phase" (set "program=phase"& set "sources=finder.cu clock.cu measure.cpp")
if "%1"=="book" (set "program=book"& set "sources=finder.cu lags.cu book.cpp")
if "%1"=="scouts" (set "program=scouts"& set "sources=scout.cu scouts.cpp")
if "%1"=="ranges" (set "program=ranges"& set "sources=outside.cu ranges.cpp")
if "%1"=="factor" (set "program=factor"& set "sources=-DG4_RECIP -DG4_ROBUST -Xcompiler /arch:AVX2 scout.cu outside.cu factor_test.cpp")
if "%1"=="ledger" (set "program=ledger"& set "sources=-DG4_RECIP -DG4_ROBUST -DG4_LEDGER -Xcompiler /arch:AVX2 scout.cu outside.cu factor_test.cpp")
if "%1"=="vault" (set "program=vault"& set "sources=-DG4_RECIP -DG4_ROBUST -Xcompiler /arch:AVX2 scout.cu outside.cu vault.cpp")
if "%1"=="wide" (set "program=wide"& set "sources=-DG4_RECIP -DG4_ROBUST -DG4_WINDOW=10 -Xcompiler /arch:AVX2 scout.cu outside.cu vault.cpp")
if "%1"=="span" (set "program=span"& set "sources=-DG4_RECIP -DG4_ROBUST -DG4_WINDOW=11 -Xcompiler /arch:AVX2 scout.cu outside.cu vault.cpp")
if "%1"=="global" (set "program=global"& set "sources=-DG4_RECIP -DG4_ROBUST -DG4_WINDOW=12 -Xcompiler /arch:AVX2 scout.cu outside.cu vault.cpp")
if "%1"=="flat" (set "program=flat"& set "sources=-DG4_RECIP -DG4_ROBUST -DG4_WINDOW=12 -DG4_FLAT -Xcompiler /arch:AVX2 scout.cu flat.cu vault.cpp")
set "common=-DG4_RECIP -DG4_ROBUST -DG4_WINDOW=12 -DG4_FLAT -DG4_ROUTE -Xcompiler /arch:AVX2 scout.cu flat.cu pairs.cu"
set "d57=-DG4_CONTEXT -DG4_SPAN -DG4_BACK -DG4_CHARGE -DG4_SEVERE"
set "d62=%d57% -DG4_ECHO -DG4_INTACT"
set "d70=%d62% -DG4_RECHECK -DG4_DUAL -DG4_FIRST"
set "d74=%d70% -DG4_TRUST=7"
if "%1"=="route" (set "program=route"& set "sources=%common% vault.cpp")
if "%1"=="bundle" (set "program=bundle"& set "sources=%common% bundle.cpp")
if "%1"=="histcheck" (set "program=histcheck"& set "sources=%d74% %common% invariants.cpp")
if "%1"=="histfull" (set "program=histfull"& set "sources=%d74% %common% bundle.cpp")
if "%1"=="hist" (set "program=hist"& set "sources=%d74% %common% vault.cpp")
if "%1"=="trust" (set "program=trust"& set "sources=%d70% -DG4_TRUST=3 %common% vault.cpp")
if "%1"=="evidence" (set "program=evidence"& set "sources=%d57% -DG4_EVIDENCE %common% echo_test.cpp")
if "%1"=="motion" (set "program=motion"& set "sources=%d57% -DG4_MOTION %common% echo_test.cpp")
if "%1"=="first" (set "program=first"& set "sources=%d70% %common% vault.cpp")
if "%1"=="dual" (set "program=dual"& set "sources=%d62% -DG4_RECHECK -DG4_DUAL %common% vault.cpp")
if "%1"=="cursors" (set "program=cursors"& set "sources=%d57% -DG4_CURSORS %common% echo_test.cpp")
if "%1"=="omit" (set "program=omit"& set "sources=%d57% -DG4_OMIT %common% echo_test.cpp")
if "%1"=="recheck" (set "program=recheck"& set "sources=%d62% -DG4_RECHECK %common% vault.cpp")
if "%1"=="ablate" (set "program=ablate"& set "sources=%d62% -DG4_ABLATE %common% ablate.cpp")
if "%1"=="aligned" (set "program=aligned"& set "sources=%d62% %common% bundle.cpp")
if "%1"=="intact" (set "program=intact"& set "sources=%d62% %common% vault.cpp")
if "%1"=="cadence" (set "program=cadence"& set "sources=%d57% -DG4_ECHO %common% vault.cpp")
if "%1"=="echoes" (set "program=echoes"& set "sources=%d57% %common% echo_test.cpp")
if "%1"=="dissect" (set "program=dissect"& set "sources=lags.cu dissect.cpp")
if "%1"=="segments" (set "program=segments"& set "sources=%d57% %common% segments.cpp")
if "%1"=="severe" (set "program=severe"& set "sources=%d57% %common% vault.cpp")
if "%1"=="charge" (set "program=charge"& set "sources=-DG4_CONTEXT -DG4_SPAN -DG4_BACK -DG4_CHARGE %common% vault.cpp")
if "%1"=="supersede" (set "program=supersede"& set "sources=-DG4_CONTEXT -DG4_SPAN -DG4_BACK %common% vault.cpp")
if "%1"=="contexts" (set "program=contexts"& set "sources=-DG4_CONTEXT -DG4_SPAN %common% vault.cpp")
if "%1"=="context" (set "program=context"& set "sources=-DG4_CONTEXT %common% vault.cpp")
if "%1"=="anatomy" (set "program=anatomy"& set "sources=%common% anatomy.cpp")
if "%1"=="invariants" (set "program=invariants"& set "sources=%common% invariants.cpp")
if "%1"=="pairs" (set "program=pairs"& set "sources=-DG4_RECIP -DG4_ROBUST -Xcompiler /arch:AVX2 scout.cu pairs.cu pair_test.cpp")
if "%1"=="reuse" (set "program=reuse"& set "sources=scout.cu reuse.cpp")
if "%1"=="literal" (set "program=literal"& set "sources=scout.cu literal.cpp")
if "%1"=="blend" (set "program=blend"& set "sources=-DG4_BLEND -DG4_RECIP -Xcompiler /arch:AVX2 scout.cu literal.cpp")
if "%1"=="dense" (set "program=dense"& set "sources=-DG4_DENSE scout.cu speed.cpp")
if "%1"=="adapt" (set "program=adapt"& set "sources=-DG4_DENSE -DG4_ADAPT scout.cu speed.cpp")
if "%1"=="simd" (set "program=simd"& set "sources=-DG4_DENSE -DG4_ADAPT -Xcompiler /arch:AVX2 scout.cu speed.cpp")
if "%1"=="recip" (set "program=recip"& set "sources=-DG4_DENSE -DG4_ADAPT -DG4_RECIP -Xcompiler /arch:AVX2 scout.cu speed.cpp")
if "%1"=="robust" (set "program=robust"& set "sources=-DG4_DENSE -DG4_ADAPT -DG4_RECIP -DG4_ROBUST -Xcompiler /arch:AVX2 scout.cu speed.cpp")
if "%1"=="vocab" (set "program=vocab"& set "sources=scout.cu alphabet.cu vocab.cpp")
for %%i in (mixed bills tally speed) do if "%1"=="%%i" (set "program=%%i"& set "sources=finder.cu %%i.cpp")
if not defined program (echo Unknown research target. 1>&2 & exit /b 1)
if "%program%"=="lab" (
  cl /nologo /std:c++20 /O2 /EHsc /W4 /utf-8 /MT bench.cpp /Fe:reference.exe >cpu.log 2>&1
  if errorlevel 1 (type cpu.log & exit /b 2)
)
if "%1"=="cpu" exit /b 0
nvcc -O3 -std=c++20 -arch=sm_120 -DG4_GPU -Xcompiler /MT,/utf-8,/O2,/EHsc %sources% -o %program%.exe >compile.log 2>&1
if errorlevel 1 (type compile.log & exit /b 3)
echo READY
