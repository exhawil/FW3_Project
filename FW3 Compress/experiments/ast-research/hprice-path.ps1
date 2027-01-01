# Count bytes entering the local match finder, then require identity with 659.
param([string]$Llvm,[string]$Lzbench,[string]$Objects)
$ErrorActionPreference='Stop'
$lib="$Lzbench/lz+entropy/zstd/lib"
$s=Get-Content -Raw "$PSScriptRoot/dispatch.c"
$k='return researchSlot(ms,seq,rep,src,len);'
if($s.IndexOf($k) -lt 0 -or $s.IndexOf($k) -ne $s.LastIndexOf($k)){throw 'dispatch'}
$s=$s.Replace($k,@'
{
        unsigned const lane=(ms->cParams.targetLength==202)?1:0;
        U64 const start=(U64)(seq->sequences-seq->sequencesStart);
        size_t const rest=researchSlot(ms,seq,rep,src,len);
        tally[lane*3]+=len;
        ++tally[lane*3+1];
        tally[lane*3+2]+=(U64)(seq->sequences-seq->sequencesStart)-start;
        return rest;
    }
'@)
$s=$s.Replace('    return researchStock(ms,seq,rep,src,len);','    tally[6]+=len;return researchStock(ms,seq,rep,src,len);')
$head=@'
static __declspec(thread) unsigned long long tally[7];
__declspec(dllexport) void readPath(unsigned long long* x){
    int i;for(i=0;i<7;++i){x[i]=tally[i];tally[i]=0;}
}
'@
Set-Content hp-path.c -Encoding ascii -Value ($head+[Environment]::NewLine+$s)
& "$Llvm/clang-cl.exe" --target=x86_64-pc-windows-msvc /nologo /MD /DNDEBUG /O2 /clang:-O3 /clang:-march=alderlake /clang:-flto=full /Gy /Gw /DLAB_SEGMENTS /DLAB_WALK /DWALK_FIXED=654 "/I$lib" /c hp-path.c
if($LASTEXITCODE){throw 'path'}
$inputs=Get-ChildItem -LiteralPath $Objects -Filter *.obj |Where-Object Name -NotIn @('lzbench.obj','rivals.obj','threadpool.obj','zstd_fast.obj','zstd_preSplit.obj','zstd_decompress_block.obj')|ForEach-Object FullName
if($inputs.Count -ne 25){throw 'objects'}
& "$Llvm/ld.lld.exe" -flavor link /nologo '/opt:ref,icf,lldlto=3' /dll /out:price1318.dll /incremental:no gate.obj paired.obj hp-path.obj decode15.obj @inputs
if($LASTEXITCODE){throw 'link'}
