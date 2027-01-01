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
Copy-Item "$homeDir/AST/Gen2/src/ast/duo-api.cpp","$homeDir/AST/Gen2/src/ast/codecs.h","$homeDir/AST/Gen2/src/ast/build-duo.ps1" $src
Get-ChildItem "$homeDir/experiments/ast-research" -File |
    Where-Object Extension -in '.hpp','.h','.inc','.ps1','.cpp','.c' | Copy-Item -Destination $lab
$file=Join-Path $lab 'profile.hpp'
$body=[IO.File]::ReadAllText($file)
if(!$body.Contains('static unsigned selectProfile(Input src)')){throw 'profile source changed'}
$body=$body.Replace('static unsigned selectProfile(Input src)','static unsigned stockProfile(Input src)')
[IO.File]::WriteAllText($file,$body+[environment]::NewLine+[IO.File]::ReadAllText("$PSScriptRoot/route-hook.hpp"))
# Expand the phrase transitions once in the private DLL.
$path="$lab/phrase-scan.hpp"
$s=[IO.File]::ReadAllText($path).Replace("`r`n","`n")
$i=$s.IndexOf('    Transition(){',[StringComparison]::Ordinal)
$j=$s.IndexOf("};`nstatic const Transition lut;",[StringComparison]::Ordinal)
if($i -lt 0 -or $j -lt $i -or !$s.Contains('U bits[65536];') -or !$s.Contains('<<(10*carry);')){throw 'phrase transition layout changed'}
[IO.File]::WriteAllText($path,$s.Substring(0,$i)+[IO.File]::ReadAllText("$PSScriptRoot/route-transition.inc")+$s.Substring($j))
# Only patch the private Gen3 parser in the scratch tree.
$path="$lab/scout.inc"
$s=[IO.File]::ReadAllText($path).Replace("`r`n","`n")
$from='        const bool recent=r0<=pos+2-lower && U32(x>>16)==MEM_read32(p+2-r0);'
$to='        const BYTE* q;'
$i=$s.IndexOf($from,[StringComparison]::Ordinal)
if($i -lt 0 -or $i -ne $s.LastIndexOf($from,[StringComparison]::Ordinal)){throw 'recent probe source changed'}
$j=$s.IndexOf($to,$i,[StringComparison]::Ordinal)
if($j -lt 0 -or !$s.Substring($i,$j-$i).Contains('if(q-r0>first && q[-1]==(q-r0)[-1])--q;')){throw 'recent match source changed'}
$recent=[IO.File]::ReadAllText("$PSScriptRoot/route-recent.inc")
$mark="        }else{`n#ifdef MISS_AUDIT`n            trace.fail();"
$k=$s.IndexOf($mark,[StringComparison]::Ordinal)
if($k -lt $j -or $k -ne $s.LastIndexOf($mark,[StringComparison]::Ordinal)){throw 'table miss source changed'}
$s=$s.Insert($k+"        }else{`n".Length,[IO.File]::ReadAllText("$PSScriptRoot/route-fallback.inc"))
[IO.File]::WriteAllText($path,$s.Substring(0,$i)+$recent+[environment]::NewLine+$s.Substring($j))

# Retain Gen2 source verbatim. Replace only the private encoder's state map.
Copy-Item -LiteralPath "$PSScriptRoot/route-stripe.hpp" -Destination "$lab/stripe.hpp"
$path="$lab/cmd-state.hpp"
$s=[IO.File]::ReadAllText($path).Replace("`r`n","`n")
foreach($token in '#include "cmd-core.hpp"','uint16_t index[M];','U head=0,at[K];B labels[M];','            at[i]=head;'){
    if(!$s.Contains($token) -or $s.IndexOf($token,[StringComparison]::Ordinal) -ne $s.LastIndexOf($token,[StringComparison]::Ordinal)){throw 'state setup source changed'}
}
$s=$s.Replace('#include "cmd-core.hpp"','#include "cmd-core.hpp"
#include "stripe.hpp"
#define CHANNEL_VEC 1').Replace('uint16_t index[M];','uint16_t index[M+15];').Replace('U head=0,at[K];B labels[M];','U head=0;')
$i=$s.IndexOf('            at[i]=head;',[StringComparison]::Ordinal)
$j=$s.IndexOf('#ifdef CMD_PEAK',$i,[StringComparison]::Ordinal)
if($j -lt $i -or !$s.Substring($i,$j-$i).Contains('enc.index[at[labels[j]]++]')){throw 'state permutation source changed'}
$s=$s.Substring(0,$i)+'            static_assert(M==256 && layout==4 && !mapOrder);
            stripe::emit((flat?states:enc.index)+head,head,f);
            head+=f;
        }
'+$s.Substring($j)
[IO.File]::WriteAllText($path,$s.Replace("`r`n","`n"))
$path="$lab/cmd-weave.hpp"
$s=[IO.File]::ReadAllText($path)
if(!$s.Contains('uint16_t states[6*M];')){throw 'flat state storage changed'}
[IO.File]::WriteAllText($path,$s.Replace('uint16_t states[6*M];','uint16_t states[6*M+15];'))

# The shipped Gen2 transform and the inverse path remain unchanged.
$path="$lab/operand.hpp"
$s=[IO.File]::ReadAllText($path)
$i=$s.IndexOf('template<bool inverse,unsigned policy>',[StringComparison]::Ordinal)
$op='#define OP(i)'
if($i -lt 0 -or !$s.Contains($op) -or $s.IndexOf($op) -ne $s.LastIndexOf($op)){throw 'operand dispatch changed'}
$forward=[IO.File]::ReadAllText("$PSScriptRoot/route-operand.inc")
$s=$s.Insert($i,$forward+[environment]::NewLine)
$s=$s.Replace($op,'    if constexpr(!inverse)if(policy==534)return forward99(data,origin);
#define OP(i)')
[IO.File]::WriteAllText($path,$s)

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
