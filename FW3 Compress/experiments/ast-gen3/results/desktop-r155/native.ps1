param([string]$Scratch,[int]$Gen)
$ErrorActionPreference='Stop'
$r=(Resolve-Path "$PSScriptRoot/../../../..").Path
$cm=((Get-Content "$r/build/CMakeCache.txt"|Where-Object {$_ -like "CMAKE_COMMAND:INTERNAL=*"}) -split '=',2)[1]
$env:TEMP=$env:TMP=$Scratch
$rev=if($Gen -eq 1){'c1528b4'}else{'fe3bf44'}
$b=New-Item -ItemType Directory -Force "$Scratch/gen$Gen"
git -C "$r/.." archive -o "$b/src.tar" "$($rev):FW3 Compress" src vendor/7zip assets/fw3.ico
if($LASTEXITCODE){throw 'sources'}
tar -xf "$b/src.tar" -C $b.FullName
if($LASTEXITCODE){throw 'extract'}
& $cm -S $PSScriptRoot -B $b.FullName -A x64 "-DGEN=$Gen" *> "$b/config.log"
if($LASTEXITCODE){Get-Content "$b/config.log" -Tail 15;throw 'configure'}
& $cm --build $b.FullName --config Release --target native --parallel 8 *> "$b/compile.log"
Get-Content "$b/compile.log" -Tail 8
if($LASTEXITCODE){throw 'compile'}
