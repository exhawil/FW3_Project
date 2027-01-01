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
# A continuation in the three-byte walk can recover both skipped bytes.
# Only the private Gen3 parser changes. Preserve the initial probe and short prefix.
$path="$lab/scout.inc"
$s=[IO.File]::ReadAllText($path)
$one='            if(q-r0>first && q[-1]==(q-r0)[-1])--q;'
if($s.IndexOf($one) -lt 0 -or $s.IndexOf($one) -ne $s.LastIndexOf($one)){throw 'recent match source changed'}
$two=@'
            if constexpr(initial || experiment!=650){
                if(q-r0>first && q[-1]==(q-r0)[-1])--q;
            }else if(r0<=pos-lower){
                // Keep the largest matching suffix of the two skipped bytes.
                const U32 v=U32((x^MEM_readLE16(p-r0))&65535);
                q=p+U32(v!=0)+U32(v>255);
            }else if(q-r0>first && q[-1]==(q-r0)[-1])--q;
'@
[IO.File]::WriteAllText($path,$s.Replace($one,$two))

# Only the disposable copy of the Duo sources gains the writable entry point.
$path="$lab/filtered.hpp"
$s=[IO.File]::ReadAllText($path)
if(!$s.Contains('namespace filtered {') -or !$s.Contains('        if(tune>=487)MEASURE_STEP(8,')){throw 'filter source changed'}
$s=$s.Replace('namespace filtered {', 'namespace filtered {
static thread_local Byte* exclusive;
static thread_local size_t exclusiveSize;')
$s=$s.Replace('        if(tune>=487)MEASURE_STEP(8,','        if(variant==573 && s.data()==exclusive && s.size()==exclusiveSize)tmp={exclusive,exclusiveSize};
        if(tune>=487)MEASURE_STEP(8,')
[IO.File]::WriteAllText($path,$s)
@'
extern "C" FWEXPORT size_t AstPackOwned(char* p,Byte* src,size_t n,Byte* dest,size_t cap) noexcept {
    filtered::exclusive=src;
    filtered::exclusiveSize=n;
    auto result=AstPack(p,src,n,dest,cap);
    filtered::exclusive=nullptr;
    filtered::exclusiveSize=0;
    return result;
}
'@|Add-Content -LiteralPath "$work/src/ast/duo-api.cpp" -Encoding ascii
$env:TEMP=$env:TMP=$work
& "$src/build-duo.ps1" -Out $work -Llvm $llvm -Vcvars $Vcvars -Xxh "$homeDir/build/_deps/engine_xxhash-src"
Copy-Item "$work/FW3Ast.dll" "$work/route.dll"
Get-FileHash "$work/route.dll"
