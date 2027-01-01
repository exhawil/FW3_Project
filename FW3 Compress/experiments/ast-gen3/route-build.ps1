param([Parameter(Mandatory)][string]$Scratch,
      [string]$Vcvars="C:/Program Files (x86)/Microsoft Visual Studio/2022/BuildTools/VC/Auxiliary/Build/vcvars64.bat")
$ErrorActionPreference='Stop'
$homeDir=(Resolve-Path "$PSScriptRoot/../..").Path
$llvm=((Get-Content "$homeDir/build/CMakeCache.txt" | Where-Object { $_.StartsWith('AST_LLVM_DIR:PATH=') }) -split '=',2)[1]
if(!(Test-Path "$llvm/clang-cl.exe")){throw 'Configure the application build first'}
$work=(New-Item -ItemType Directory -Path $Scratch).FullName
$src=New-Item -ItemType Directory "$work/src/ast"
$lab=New-Item -ItemType Directory "$work/experiments/ast-research"
$vendor=New-Item -ItemType Directory "$work/vendor/ast1989"
Copy-Item "$homeDir/vendor/ast1989/lib" $vendor -Recurse
Copy-Item "$homeDir/src/ast/duo-api.cpp","$homeDir/src/ast/codecs.h","$homeDir/src/ast/build-duo.ps1" $src
Get-ChildItem "$homeDir/experiments/ast-research" -File |
    Where-Object Extension -in '.hpp','.h','.inc','.ps1','.cpp','.c' | Copy-Item -Destination $lab
$file=Join-Path $lab 'profile.hpp'
$body=[IO.File]::ReadAllText($file)
if(!$body.Contains('static unsigned selectProfile(Input src)')){throw 'profile source changed'}
$body=$body.Replace('static unsigned selectProfile(Input src)','static unsigned stockProfile(Input src)')
[IO.File]::WriteAllText($file,$body+[environment]::NewLine+[IO.File]::ReadAllText("$PSScriptRoot/route-hook.hpp"))
$env:TEMP=$env:TMP=$work
& "$src/build-duo.ps1" -Out $work -Llvm $llvm -Vcvars $Vcvars -Xxh "$homeDir/build/_deps/engine_xxhash-src"
Copy-Item "$work/FW3Ast.dll" "$work/route.dll"
Get-FileHash "$work/route.dll"
