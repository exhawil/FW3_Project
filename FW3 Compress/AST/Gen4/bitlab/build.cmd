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
set "readWindow=12"
if "%1"=="reader14" set "readWindow=14"
if "%1"=="reader" goto reader
if "%1"=="reader14" goto reader
goto research
:reader
(
  cl /nologo /std:c++20 /O2 /EHsc /W4 /utf-8 /MT /DG4_REFERENCE /DG4_WINDOW=%readWindow% read.cpp /Fe:g4read.exe >read.log 2>&1
  if errorlevel 1 (type read.log & exit /b 2)
  echo READER
  exit /b 0
)
:research
set "program="
for %%i in ("" lab cpu) do if "%~1"=="%%~i" set "program=lab"
set "verifyWindow=12"
if "%1"=="verify14" set "verifyWindow=14"
if "%1"=="verify" goto verify
if "%1"=="verify14" goto verify
goto configure
:verify
(
  cl /nologo /std:c++20 /O2 /EHsc /W4 /utf-8 /MD /arch:AVX2 /fsanitize=address /DG4_AVXCLOUD /DG4_READY /DG4_SECTORS /DG4_RECIP /DG4_WINDOW=%verifyWindow% verify.cpp /Fe:verify.exe /link /STACK:8388608 >verify.log 2>&1
  if errorlevel 1 (type verify.log & exit /b 2)
  verify.exe
  if errorlevel 1 exit /b 4
  exit /b 0
)
:configure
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
if "%1"=="lattice" (set "program=lattice"& set "sources=%d74% -DG4_SELECTIVE -DG4_MESH -DG4_CORRELATE -DG4_BOTH=2 -DG4_ISLANDS -DG4_LIFTED -DG4_MIRROR -DG4_SAMPLE_TURN=4 -DG4_FITTED -DG4_DRIFT -DG4_AVXCLOUD -DG4_STENCIL -DG4_MOVING -DG4_CONCURRENT -DG4_FAILSOFT -DG4_VOTE_BITS=16 -DG4_READY -DG4_PIPE -DG4_SECTORS -DG4_RECIP -DG4_ROBUST -DG4_WINDOW=14 -DG4_FLAT -DG4_ROUTE -Xcompiler /arch:AVX2 scout.cu flat.cu pairs.cu lift.cu mirror.cu drift.cu vault.cpp")
if "%1"=="latticecheck" (set "program=latticecheck"& set "sources=%d74% -DG4_SELECTIVE -DG4_MESH -DG4_CORRELATE -DG4_BOTH=2 -DG4_ISLANDS -DG4_LIFTED -DG4_MIRROR -DG4_SAMPLE_TURN=4 -DG4_FITTED -DG4_DRIFT -DG4_AVXCLOUD -DG4_STENCIL -DG4_MOVING -DG4_CONCURRENT -DG4_FAILSOFT -DG4_VOTE_BITS=16 -DG4_READY -DG4_PIPE -DG4_SECTORS -DG4_RECIP -DG4_ROBUST -DG4_WINDOW=14 -DG4_FLAT -DG4_ROUTE -Xcompiler /arch:AVX2 scout.cu flat.cu pairs.cu lift.cu mirror.cu drift.cu invariants.cpp")
if "%1"=="sectorfull" (set "program=sectorfull"& set "sources=%d74% -DG4_SELECTIVE -DG4_MESH -DG4_CORRELATE -DG4_BOTH=2 -DG4_ISLANDS -DG4_LIFTED -DG4_MIRROR -DG4_SAMPLE_TURN=4 -DG4_FITTED -DG4_DRIFT -DG4_AVXCLOUD -DG4_STENCIL -DG4_MOVING -DG4_CONCURRENT -DG4_FAILSOFT -DG4_VOTE_BITS=16 -DG4_READY -DG4_PIPE -DG4_SECTORS -DG4_RECIP -DG4_ROBUST -DG4_WINDOW=14 -DG4_FLAT -DG4_ROUTE -Xcompiler /arch:AVX2 scout.cu flat.cu pairs.cu lift.cu mirror.cu drift.cu bundle.cpp")
if "%1"=="pipefull" (set "program=pipefull"& set "sources=%d74% -DG4_SELECTIVE -DG4_MESH -DG4_CORRELATE -DG4_BOTH=2 -DG4_ISLANDS -DG4_LIFTED -DG4_MIRROR -DG4_SAMPLE_TURN=4 -DG4_FITTED -DG4_DRIFT -DG4_AVXCLOUD -DG4_STENCIL -DG4_MOVING -DG4_CONCURRENT -DG4_FAILSOFT -DG4_VOTE_BITS=16 -DG4_READY -DG4_PIPE -DG4_RECIP -DG4_ROBUST -DG4_WINDOW=14 -DG4_FLAT -DG4_ROUTE -Xcompiler /arch:AVX2 scout.cu flat.cu pairs.cu lift.cu mirror.cu drift.cu bundle.cpp")
if "%1"=="budgeted" (set "program=budgeted"& set "sources=%d74% -DG4_SELECTIVE -DG4_MESH -DG4_CORRELATE -DG4_BOTH=2 -DG4_ISLANDS -DG4_LIFTED -DG4_MIRROR -DG4_SAMPLE_TURN=4 -DG4_FITTED -DG4_DRIFT -DG4_AVXCLOUD -DG4_STENCIL -DG4_MOVING -DG4_CONCURRENT -DG4_FAILSOFT -DG4_VOTE_BITS=16 -DG4_READY -DG4_PIPE -DG4_BUDGET -DG4_PROFILE -DG4_RECIP -DG4_ROBUST -DG4_WINDOW=14 -DG4_FLAT -DG4_ROUTE -Xcompiler /arch:AVX2 scout.cu flat.cu pairs.cu lift.cu mirror.cu drift.cu opaque.cpp")
if "%1"=="detail" (set "program=detail"& set "sources=%d74% -DG4_SELECTIVE -DG4_MESH -DG4_CORRELATE -DG4_BOTH=2 -DG4_ISLANDS -DG4_LIFTED -DG4_MIRROR -DG4_SAMPLE_TURN=4 -DG4_FITTED -DG4_DRIFT -DG4_AVXCLOUD -DG4_STENCIL -DG4_MOVING -DG4_CONCURRENT -DG4_FAILSOFT -DG4_VOTE_BITS=16 -DG4_READY -DG4_PIPE -DG4_DETAIL -DG4_PROFILE -DG4_RECIP -DG4_ROBUST -DG4_WINDOW=14 -DG4_FLAT -DG4_ROUTE -Xcompiler /arch:AVX2 scout.cu flat.cu pairs.cu lift.cu mirror.cu drift.cu opaque.cpp")
if "%1"=="pipelined" (set "program=pipelined"& set "sources=%d74% -DG4_SELECTIVE -DG4_MESH -DG4_CORRELATE -DG4_BOTH=2 -DG4_ISLANDS -DG4_LIFTED -DG4_MIRROR -DG4_SAMPLE_TURN=4 -DG4_FITTED -DG4_DRIFT -DG4_AVXCLOUD -DG4_STENCIL -DG4_MOVING -DG4_CONCURRENT -DG4_FAILSOFT -DG4_VOTE_BITS=16 -DG4_READY -DG4_PIPE -DG4_PROFILE -DG4_RECIP -DG4_ROBUST -DG4_WINDOW=14 -DG4_FLAT -DG4_ROUTE -Xcompiler /arch:AVX2 scout.cu flat.cu pairs.cu lift.cu mirror.cu drift.cu opaque.cpp")
if "%1"=="streaming" (set "program=streaming"& set "sources=%d74% -DG4_SELECTIVE -DG4_MESH -DG4_CORRELATE -DG4_BOTH=2 -DG4_ISLANDS -DG4_LIFTED -DG4_MIRROR -DG4_SAMPLE_TURN=4 -DG4_FITTED -DG4_DRIFT -DG4_AVXCLOUD -DG4_STENCIL -DG4_MOVING -DG4_CONCURRENT -DG4_FAILSOFT -DG4_VOTE_BITS=16 -DG4_READY -DG4_PIPE -DG4_RECIP -DG4_ROBUST -DG4_WINDOW=14 -DG4_FLAT -DG4_ROUTE -Xcompiler /arch:AVX2 scout.cu flat.cu pairs.cu lift.cu mirror.cu drift.cu vault.cpp")
if "%1"=="divide" (set "program=divide"& set "sources=%d74% -DG4_SELECTIVE -DG4_MESH -DG4_CORRELATE -DG4_BOTH=2 -DG4_ISLANDS -DG4_LIFTED -DG4_MIRROR -DG4_SAMPLE_TURN=4 -DG4_FITTED -DG4_DRIFT -DG4_AVXCLOUD -DG4_STENCIL -DG4_MOVING -DG4_CONCURRENT -DG4_FAILSOFT -DG4_VOTE_BITS=16 -DG4_READY -DG4_MINIDIV -DG4_PROFILE -DG4_RECIP -DG4_ROBUST -DG4_WINDOW=14 -DG4_FLAT -DG4_ROUTE -Xcompiler /arch:AVX2 scout.cu flat.cu pairs.cu lift.cu mirror.cu drift.cu opaque.cpp")
if "%1"=="awake" (set "program=awake"& set "sources=%d74% -DG4_SELECTIVE -DG4_MESH -DG4_CORRELATE -DG4_BOTH=2 -DG4_ISLANDS -DG4_LIFTED -DG4_MIRROR -DG4_SAMPLE_TURN=4 -DG4_FITTED -DG4_DRIFT -DG4_AVXCLOUD -DG4_STENCIL -DG4_MOVING -DG4_CONCURRENT -DG4_FAILSOFT -DG4_VOTE_BITS=16 -DG4_READY -DG4_PROFILE -DG4_RECIP -DG4_ROBUST -DG4_WINDOW=14 -DG4_FLAT -DG4_ROUTE -Xcompiler /arch:AVX2 scout.cu flat.cu pairs.cu lift.cu mirror.cu drift.cu opaque.cpp")
if "%1"=="latest" (set "program=latest"& set "sources=%d74% -DG4_SELECTIVE -DG4_MESH -DG4_CORRELATE -DG4_BOTH=2 -DG4_ISLANDS -DG4_LIFTED -DG4_MIRROR -DG4_SAMPLE_TURN=4 -DG4_FITTED -DG4_DRIFT -DG4_AVXCLOUD -DG4_STENCIL -DG4_MOVING -DG4_CONCURRENT -DG4_FAILSOFT -DG4_VOTE_BITS=16 -DG4_PROFILE -DG4_RECIP -DG4_ROBUST -DG4_WINDOW=14 -DG4_FLAT -DG4_ROUTE -Xcompiler /arch:AVX2 scout.cu flat.cu pairs.cu lift.cu mirror.cu drift.cu opaque.cpp")
if "%1"=="discover" (set "program=discover"& set "sources=%d74% -DG4_SELECTIVE -DG4_MESH -DG4_CORRELATE -DG4_BOTH=2 -DG4_ISLANDS -DG4_LIFTED -DG4_MIRROR -DG4_SAMPLE_TURN=4 -DG4_FITTED -DG4_DRIFT -DG4_AVXCLOUD -DG4_STENCIL -DG4_MOVING -DG4_CONCURRENT -DG4_FAILSOFT -DG4_VOTE_BITS=16 -DG4_PROFILE -DG4_RECIP -DG4_ROBUST -DG4_WINDOW=14 -DG4_FLAT -DG4_ROUTE -Xcompiler /arch:AVX2 scout.cu flat.cu pairs.cu lift.cu mirror.cu drift.cu dense_test.cpp")
if "%1"=="soft17" (set "program=soft17"& set "sources=-DG4_RECIP -DG4_MOVING -DG4_FAILSOFT -Xcompiler /arch:AVX2 drift.cu drift_test.cpp")
if "%1"=="softvote" (set "program=softvote"& set "sources=-DG4_RECIP -DG4_MOVING -DG4_FAILSOFT -DG4_VOTE_BITS=16 -Xcompiler /arch:AVX2 drift.cu drift_test.cpp")
if "%1"=="shortvote" (set "program=shortvote"& set "sources=-DG4_RECIP -DG4_MOVING -DG4_THIN_VOTE=1 -Xcompiler /arch:AVX2 drift.cu drift_test.cpp")
if "%1"=="checkoverlap" (set "program=checkoverlap"& set "sources=%d74% -DG4_SELECTIVE -DG4_MESH -DG4_CORRELATE -DG4_BOTH=2 -DG4_ISLANDS -DG4_LIFTED -DG4_MIRROR -DG4_SAMPLE_TURN=4 -DG4_FITTED -DG4_DRIFT -DG4_AVXCLOUD -DG4_STENCIL -DG4_MOVING -DG4_CONCURRENT -DG4_PROFILE -DG4_RECIP -DG4_ROBUST -DG4_WINDOW=14 -DG4_FLAT -DG4_ROUTE -Xcompiler /arch:AVX2 scout.cu flat.cu pairs.cu lift.cu mirror.cu drift.cu opaque.cpp")
if "%1"=="overlap" (set "program=overlap"& set "sources=%d74% -DG4_SELECTIVE -DG4_MESH -DG4_CORRELATE -DG4_BOTH=2 -DG4_ISLANDS -DG4_LIFTED -DG4_MIRROR -DG4_SAMPLE_TURN=4 -DG4_FITTED -DG4_DRIFT -DG4_AVXCLOUD -DG4_STENCIL -DG4_MOVING -DG4_CONCURRENT -DG4_RECIP -DG4_ROBUST -DG4_WINDOW=14 -DG4_FLAT -DG4_ROUTE -Xcompiler /arch:AVX2 scout.cu flat.cu pairs.cu lift.cu mirror.cu drift.cu vault.cpp")
if "%1"=="mapped" (set "program=mapped"& set "sources=%d74% -DG4_SELECTIVE -DG4_MESH -DG4_CORRELATE -DG4_BOTH=2 -DG4_ISLANDS -DG4_LIFTED -DG4_MIRROR -DG4_SAMPLE_TURN=4 -DG4_FITTED -DG4_DRIFT -DG4_AVXCLOUD -DG4_STENCIL -DG4_MOVING -DG4_RECIP -DG4_ROBUST -DG4_WINDOW=14 -DG4_FLAT -DG4_ROUTE -Xcompiler /arch:AVX2 scout.cu flat.cu pairs.cu lift.cu mirror.cu drift.cu vault.cpp")
if "%1"=="vlocal" (set "program=vlocal"& set "sources=%d74% -DG4_SELECTIVE -DG4_MESH -DG4_CORRELATE -DG4_BOTH=2 -DG4_ISLANDS -DG4_LIFTED -DG4_MIRROR -DG4_SAMPLE_TURN=4 -DG4_FITTED -DG4_DRIFT -DG4_AVXCLOUD -DG4_STENCIL -DG4_MOVING -DG4_PROFILE -DG4_RECIP -DG4_ROBUST -DG4_WINDOW=14 -DG4_FLAT -DG4_ROUTE -Xcompiler /arch:AVX2 scout.cu flat.cu pairs.cu lift.cu mirror.cu drift.cu varied.cpp")
if "%1"=="vtrack" (set "program=vtrack"& set "sources=%d74% -DG4_SELECTIVE -DG4_MESH -DG4_CORRELATE -DG4_BOTH=2 -DG4_ISLANDS -DG4_LIFTED -DG4_MIRROR -DG4_SAMPLE_TURN=4 -DG4_FITTED -DG4_DRIFT -DG4_AVXCLOUD -DG4_STENCIL -DG4_PROFILE -DG4_RECIP -DG4_ROBUST -DG4_WINDOW=14 -DG4_FLAT -DG4_ROUTE -Xcompiler /arch:AVX2 scout.cu flat.cu pairs.cu lift.cu mirror.cu drift.cu varied.cpp")
if "%1"=="vbase" (set "program=vbase"& set "sources=%d74% -DG4_SELECTIVE -DG4_MESH -DG4_CORRELATE -DG4_BOTH=2 -DG4_ISLANDS -DG4_LIFTED -DG4_MIRROR -DG4_SAMPLE_TURN=4 -DG4_FITTED -DG4_PROFILE -DG4_RECIP -DG4_ROBUST -DG4_WINDOW=14 -DG4_FLAT -DG4_ROUTE -Xcompiler /arch:AVX2 scout.cu flat.cu pairs.cu lift.cu mirror.cu varied.cpp")
if "%1"=="guarded" (set "program=guarded"& set "sources=%d74% -DG4_SELECTIVE -DG4_MESH -DG4_CORRELATE -DG4_BOTH=2 -DG4_ISLANDS -DG4_LIFTED -DG4_MIRROR -DG4_SAMPLE_TURN=4 -DG4_FITTED -DG4_DRIFT -DG4_AVXCLOUD -DG4_STENCIL -DG4_PROFILE -DG4_RECIP -DG4_ROBUST -DG4_WINDOW=14 -DG4_FLAT -DG4_ROUTE -Xcompiler /arch:AVX2 scout.cu flat.cu pairs.cu lift.cu mirror.cu drift.cu opaque.cpp")
if "%1"=="trackedfiles" (set "program=trackedfiles"& set "sources=%d74% -DG4_SELECTIVE -DG4_MESH -DG4_CORRELATE -DG4_BOTH=2 -DG4_ISLANDS -DG4_LIFTED -DG4_MIRROR -DG4_SAMPLE_TURN=4 -DG4_FITTED -DG4_DRIFT -DG4_AVXCLOUD -DG4_EARLY_DRIFT -DG4_PROFILE -DG4_RECIP -DG4_ROBUST -DG4_WINDOW=14 -DG4_FLAT -DG4_ROUTE -Xcompiler /arch:AVX2 scout.cu flat.cu pairs.cu lift.cu mirror.cu drift.cu opaque.cpp")
if "%1"=="templatecheck" (set "program=templatecheck"& set "sources=-DG4_RECIP -DG4_AVXCLOUD -DG4_DEBUG_LOC -Xcompiler /arch:AVX2 stencil_test.cpp")
if "%1"=="masked" (set "program=masked"& set "sources=%d74% -DG4_SELECTIVE -DG4_MESH -DG4_CORRELATE -DG4_BOTH=2 -DG4_ISLANDS -DG4_LIFTED -DG4_MIRROR -DG4_SAMPLE_TURN=4 -DG4_FITTED -DG4_DRIFT -DG4_AVXCLOUD -DG4_EARLY_DRIFT -DG4_PROFILE -DG4_RECIP -DG4_ROBUST -DG4_WINDOW=14 -DG4_FLAT -DG4_ROUTE -Xcompiler /arch:AVX2 scout.cu flat.cu pairs.cu lift.cu mirror.cu drift.cu dense_test.cpp")
if "%1"=="traced" (set "program=traced"& set "sources=%d74% -DG4_SELECTIVE -DG4_MESH -DG4_CORRELATE -DG4_BOTH=2 -DG4_ISLANDS -DG4_LIFTED -DG4_MIRROR -DG4_SAMPLE_TURN=4 -DG4_FITTED -DG4_DRIFT -DG4_AVXCLOUD -DG4_PROFILE -DG4_RECIP -DG4_ROBUST -DG4_WINDOW=14 -DG4_FLAT -DG4_ROUTE -Xcompiler /arch:AVX2 scout.cu flat.cu pairs.cu lift.cu mirror.cu drift.cu dense_test.cpp")
if "%1"=="follow" (set "program=follow"& set "sources=-DG4_RECIP -DG4_AVXCLOUD -Xcompiler /arch:AVX2 drift.cu follow_test.cpp")
if "%1"=="avxtrack" (set "program=avxtrack"& set "sources=-DG4_RECIP -DG4_SPREAD -DG4_CLOUD_WIDTH=16 -DG4_AVXCLOUD -Xcompiler /arch:AVX2 drift.cu corridor_test.cpp")
if "%1"=="longtrack" (set "program=longtrack"& set "sources=-DG4_RECIP -DG4_SPREAD -DG4_CLOUD_WIDTH=16 -Xcompiler /arch:AVX2 drift.cu corridor_test.cpp")
if "%1"=="track" (set "program=track"& set "sources=-DG4_RECIP -DG4_SPREAD -Xcompiler /arch:AVX2 drift.cu corridor_test.cpp")
if "%1"=="drift" (set "program=drift"& set "sources=-DG4_RECIP -Xcompiler /arch:AVX2 drift.cu drift_test.cpp")
if "%1"=="votes" (set "program=votes"& set "sources=-DG4_RECIP -Xcompiler /arch:AVX2 votes_test.cpp")
if "%1"=="wcloud" (set "program=wcloud"& set "sources=-DG4_RECIP -DG4_CLOUD_WIDTH=16 -Xcompiler /arch:AVX2 cloud_test.cpp")
if "%1"=="cloud" (set "program=cloud"& set "sources=-DG4_RECIP -Xcompiler /arch:AVX2 cloud_test.cpp")
if "%1"=="duet" (set "program=duet"& set "sources=%d74% -DG4_SELECTIVE -DG4_MESH -DG4_CORRELATE -DG4_BOTH=2 -DG4_ISLANDS -DG4_LIFTED -DG4_MIRROR -DG4_SAMPLE_TURN=4 -DG4_FITTED -DG4_RECIP -DG4_ROBUST -DG4_WINDOW=14 -DG4_FLAT -DG4_ROUTE -Xcompiler /arch:AVX2 scout.cu flat.cu pairs.cu lift.cu mirror.cu dense_test.cpp")
if "%1"=="mapfull" (set "program=mapfull"& set "sources=%d74% -DG4_SELECTIVE -DG4_MESH -DG4_CORRELATE -DG4_BOTH=2 -DG4_ISLANDS -DG4_LIFTED -DG4_MIRROR -DG4_SAMPLE_TURN=4 -DG4_FITTED -DG4_RECIP -DG4_ROBUST -DG4_WINDOW=14 -DG4_FLAT -DG4_ROUTE -Xcompiler /arch:AVX2 scout.cu flat.cu pairs.cu lift.cu mirror.cu bundle.cpp")
if "%1"=="gputest" (set "program=gputest"& set "sources=%d74% -DG4_SELECTIVE -DG4_MESH -DG4_CORRELATE -DG4_BOTH=2 -DG4_ISLANDS -DG4_LIFTED -DG4_MIRROR -DG4_SAMPLE_TURN=4 -DG4_FITTED -DG4_RECIP -DG4_ROBUST -DG4_WINDOW=14 -DG4_FLAT -DG4_ROUTE -Xcompiler /arch:AVX2 scout.cu flat.cu pairs.cu lift.cu mirror.cu invariants.cpp")
if "%1"=="map" (set "program=map"& set "sources=%d74% -DG4_SELECTIVE -DG4_MESH -DG4_CORRELATE -DG4_BOTH=2 -DG4_ISLANDS -DG4_LIFTED -DG4_MIRROR -DG4_SAMPLE_TURN=4 -DG4_FITTED -DG4_RECIP -DG4_ROBUST -DG4_WINDOW=14 -DG4_FLAT -DG4_ROUTE -Xcompiler /arch:AVX2 scout.cu flat.cu pairs.cu lift.cu mirror.cu vault.cpp")
if "%1"=="fitted" (set "program=fitted"& set "sources=%d74% -DG4_SELECTIVE -DG4_MESH -DG4_CORRELATE -DG4_BOTH=2 -DG4_ISLANDS -DG4_LIFTED -DG4_MIRROR -DG4_SAMPLE_TURN=4 -DG4_FITTED -DG4_PROFILE -DG4_RECIP -DG4_ROBUST -DG4_WINDOW=14 -DG4_FLAT -DG4_ROUTE -Xcompiler /arch:AVX2 scout.cu flat.cu pairs.cu lift.cu mirror.cu opaque.cpp")
if "%1"=="gigabit" (set "program=gigabit"& set "sources=%d74% -DG4_SELECTIVE -DG4_MESH -DG4_CORRELATE -DG4_BOTH=2 -DG4_ISLANDS -DG4_LIFTED -DG4_MIRROR -DG4_SAMPLE_TURN=4 -DG4_RECIP -DG4_ROBUST -DG4_WINDOW=14 -DG4_FLAT -DG4_ROUTE -Xcompiler /arch:AVX2 scout.cu flat.cu pairs.cu lift.cu mirror.cu bundle.cpp")
if "%1"=="bearingfull" (set "program=bearingfull"& set "sources=%d74% -DG4_SELECTIVE -DG4_MESH -DG4_CORRELATE -DG4_BOTH=2 -DG4_ISLANDS -DG4_LIFTED -DG4_MIRROR -DG4_SAMPLE_TURN=4 %common% lift.cu mirror.cu bundle.cpp")
if "%1"=="broader" (set "program=broader"& set "sources=%d74% -DG4_SELECTIVE -DG4_MESH -DG4_CORRELATE -DG4_BOTH=2 -DG4_ISLANDS -DG4_LIFTED -DG4_MIRROR -DG4_SAMPLE_TURN=4 -DG4_RECIP -DG4_ROBUST -DG4_WINDOW=13 -DG4_FLAT -DG4_ROUTE -Xcompiler /arch:AVX2 scout.cu flat.cu pairs.cu lift.cu mirror.cu bundle.cpp")
if "%1"=="bearing" (set "program=bearing"& set "sources=%d74% -DG4_SELECTIVE -DG4_MESH -DG4_CORRELATE -DG4_BOTH=2 -DG4_ISLANDS -DG4_LIFTED -DG4_MIRROR -DG4_SAMPLE_TURN=4 -DG4_PROFILE %common% lift.cu mirror.cu opaque.cpp")
if "%1"=="direction" (set "program=direction"& set "sources=%d74% -DG4_SELECTIVE -DG4_MESH -DG4_CORRELATE -DG4_BOTH=2 -DG4_ISLANDS -DG4_LIFTED -DG4_MIRROR -DG4_PROFILE %common% lift.cu mirror.cu opaque.cpp")
if "%1"=="turn" (set "program=turn"& set "sources=-DG4_RECIP -Xcompiler /arch:AVX2 mirror.cu turn_test.cpp")
if "%1"=="mirror" (set "program=mirror"& set "sources=-DG4_RECIP -Xcompiler /arch:AVX2 mirror_test.cpp")
if "%1"=="holes" (set "program=holes"& set "sources=-DG4_RECIP -Xcompiler /arch:AVX2 holes_test.cpp")
if "%1"=="mass" (set "program=mass"& set "sources=-DG4_RECIP -Xcompiler /arch:AVX2 population_test.cpp")
if "%1"=="isolated" (set "program=isolated"& set "sources=%d74% -DG4_SELECTIVE -DG4_MESH -DG4_CORRELATE -DG4_BOTH=2 -DG4_ISLANDS -DG4_LIFTED -DG4_INDEPENDENT %common% lift.cu opaque.cpp")
if "%1"=="levelcheck" (set "program=levelcheck"& set "sources=%d74% -DG4_SELECTIVE -DG4_MESH -DG4_CORRELATE -DG4_BOTH=2 -DG4_ISLANDS -DG4_LIFTED -DG4_PROFILE %common% lift.cu opaque.cpp")
if "%1"=="levelfull" (set "program=levelfull"& set "sources=%d74% -DG4_SELECTIVE -DG4_MESH -DG4_CORRELATE -DG4_BOTH=2 -DG4_ISLANDS -DG4_LIFTED %common% lift.cu bundle.cpp")
if "%1"=="levels" (set "program=levels"& set "sources=%d74% -DG4_SELECTIVE -DG4_MESH -DG4_CORRELATE -DG4_BOTH=2 -DG4_ISLANDS -DG4_LIFTED %common% lift.cu vault.cpp")
if "%1"=="lift" (set "program=lift"& set "sources=%d74% -DG4_SELECTIVE -DG4_MESH -DG4_CORRELATE -DG4_BOTH=2 -DG4_ISLANDS %common% lift.cu lift_test.cpp")
if "%1"=="hidden" (set "program=hidden"& set "sources=%d74% -DG4_SELECTIVE -DG4_MESH -DG4_CORRELATE -DG4_BOTH=2 -DG4_ISLANDS %common% vault.cpp")
if "%1"=="islands" (set "program=islands"& set "sources=%d74% -DG4_SELECTIVE -DG4_MESH -DG4_CORRELATE -DG4_BOTH=2 -DG4_ISLANDS -DG4_PROFILE %common% opaque.cpp")
if "%1"=="weak" (set "program=weak"& set "sources=%d74% -DG4_SELECTIVE -DG4_MESH -DG4_CORRELATE -DG4_BOTH=2 -DG4_PROFILE %common% opaque.cpp")
if "%1"=="compete" (set "program=compete"& set "sources=%d74% -DG4_SELECTIVE -DG4_MESH -DG4_CORRELATE -DG4_PROFILE -DG4_BOTH %common% opaque.cpp")
if "%1"=="graded" (set "program=graded"& set "sources=%d74% -DG4_SELECTIVE -DG4_MESH -DG4_CORRELATE -DG4_PROFILE %common% opaque.cpp")
if "%1"=="corr" (set "program=corr"& set "sources=-DG4_RECIP -DG4_COMPACT -DG4_LANES=4 -DG4_CORRELATE -Xcompiler /arch:AVX2 prior_test.cpp")
if "%1"=="mesh" (set "program=mesh"& set "sources=%d74% -DG4_PROFILE -DG4_SELECTIVE -DG4_MESH %common% opaque.cpp")
if "%1"=="packed" (set "program=packed"& set "sources=-DG4_RECIP -DG4_COMPACT -DG4_LANES=4 -DG4_DIRECT -Xcompiler /arch:AVX2 prior_test.cpp")
if "%1"=="four" (set "program=four"& set "sources=-DG4_RECIP -DG4_COMPACT -DG4_LANES=4 -Xcompiler /arch:AVX2 prior_test.cpp")
if "%1"=="lanes" (set "program=lanes"& set "sources=-DG4_RECIP -DG4_COMPACT -DG4_LANES=2 -Xcompiler /arch:AVX2 prior_test.cpp")
if "%1"=="ahead" (set "program=ahead"& set "sources=-DG4_RECIP -DG4_COMPACT -DG4_LOOK=6 -Xcompiler /arch:AVX2 prior_test.cpp")
if "%1"=="tiny" (set "program=tiny"& set "sources=-DG4_RECIP -DG4_COMPACT -Xcompiler /arch:AVX2 prior_test.cpp")
if "%1"=="wider" (set "program=wider"& set "sources=-DG4_RECIP -Xcompiler /arch:AVX2 prior_test.cpp")
if "%1"=="priors" (set "program=priors"& set "sources=-DG4_RECIP -Xcompiler /arch:AVX2 prior_test.cpp")
if "%1"=="selective" (set "program=selective"& set "sources=%d74% -DG4_PROFILE -DG4_SELECTIVE %common% opaque.cpp")
if "%1"=="profile" (set "program=profile"& set "sources=%d74% -DG4_PROFILE %common% opaque.cpp")
if "%1"=="opaque" (set "program=opaque"& set "sources=%d74% %common% opaque.cpp")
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
