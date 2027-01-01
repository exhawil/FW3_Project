param(
    [string]$Out="$HOME/Documents/FW3 Data/FW3 Compress/AST Bench/Temp/Gen3",
    [string]$Vcvars="C:/Program Files (x86)/Microsoft Visual Studio/2022/BuildTools/VC/Auxiliary/Build/vcvars64.bat",
    [string]$Xxh="$PSScriptRoot/../../build/_deps/engine_xxhash-src"
)
$ErrorActionPreference='Stop'
if(!(Test-Path "$Xxh/xxhash.h")){throw 'Configure FW3 Compress to populate xxHash first'}
$dir=New-Item -ItemType Directory -Force -Path $Out
$include=(Resolve-Path $Xxh).Path
Push-Location -LiteralPath $dir.FullName
try{
    foreach($item in 'main','bench','check','asan','io-pairs','read-check','read-asan','io-study','io-grid','study-check','study-asan','parcel','inside-audit','split-audit'){
        $source=if($item -eq 'asan'){'check'}elseif($item -eq 'read-asan'){'read-check'}elseif($item -eq 'study-asan'){'study-check'}else{$item}
        $name=if($item -eq 'main'){'ast3'}elseif($item -eq 'check'){'test'}else{$item}
        $extra=if($item -in 'asan','read-asan','study-asan'){'/fsanitize=address /Zi'}else{''}
        @"
@echo off
call "$Vcvars" >nul
if errorlevel 1 exit /b 1
set "TMP=%CD%"
set "TEMP=%CD%"
cl /nologo /O2 /std:c++20 /EHsc /MD /utf-8 /DNOMINMAX /arch:AVX2 $extra /I"$include" /I"$PSScriptRoot" "$PSScriptRoot/$source.cpp" /Fe$name.exe /Fo$name.obj
"@ |Set-Content -Encoding ascii "make-$name.cmd"
        & ".\make-$name.cmd"
        if($LASTEXITCODE){throw "build $name"}
    }
}finally{Pop-Location}
