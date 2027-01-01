param(
    [Parameter(Mandatory)][string]$Llvm,
    [Parameter(Mandatory)][string]$Lzbench,
    [Parameter(Mandatory)][string]$Objects,
    [Parameter(Mandatory)][string]$Scratch,
    [switch]$Probe
)
$ErrorActionPreference='Stop'
$lib=(Resolve-Path "$Lzbench/lz+entropy/zstd/lib").Path
$objectsToLink=Get-ChildItem -LiteralPath $Objects -Filter *.obj |
    Where-Object Name -NotIn @('lzbench.obj','rivals.obj','threadpool.obj','zstd_decompress_block.obj') |
    ForEach-Object FullName
$traceObjects=@('trace_block.obj')
$out='trace'
if ($Probe) {
    $out='probe'
    $objectsToLink=$objectsToLink | Where-Object { (Split-Path $_ -Leaf) -ne 'zstd_fast.obj' }
    $fast=[IO.File]::ReadAllText("$lib/compress/zstd_fast.c")
    $start=$fast.IndexOf('size_t ZSTD_compressBlock_fast_noDict_generic(')
    $end=$fast.IndexOf('#define ZSTD_GEN_FAST_FN',$start)
    $body=$fast.Substring($start,$end-$start)
    $stores='hashTable\[(.+?)\] = (.+?);'
    $check='if (matchFound(ip0, base + matchIdx, matchIdx, prefixStartIndex))'
    $preempt='ip0 = ip2;'
    if ([regex]::Matches($body,$stores).Count -ne 8 -or
        $body.Split([string[]]@($check),[StringSplitOptions]::None).Length -ne 3 -or
        $body.Split([string[]]@($preempt),[StringSplitOptions]::None).Length -ne 2) { throw 'Unexpected fast parser' }
    $body=[regex]::Replace($body,$stores,'$0 probeWrite(base+($2),(unsigned)($1));')
    $body=$body.Replace($check,'probeRead(ip0,base+matchIdx,matchIdx>=prefixStartIndex); '+$check)
    $body=$body.Replace($preempt,'probePreempt(ip0); probePreempt(ip1); '+$preempt)
    $decl="extern void probeRead(const unsigned char*,const unsigned char*,unsigned); extern void probeWrite(const unsigned char*,unsigned); extern void probePreempt(const unsigned char*);`n"
    [IO.File]::WriteAllText("$Scratch/probe_fast.c",$decl+$fast.Substring(0,$start)+$body+$fast.Substring($end))
    $traceObjects+='probe_fast.obj'
}
$source=[IO.File]::ReadAllText("$lib/decompress/zstd_decompress_block.c")
foreach ($needle in 'return seq;', '/* blockType == blockCompressed */') {
    if (($source.Split([string[]]@($needle),[StringSplitOptions]::None)).Length -ne 2) {
        throw "Unexpected Zstd source structure for $needle"
    }
}
$source=$source.Replace('return seq;', '{ extern void traceHit(size_t,size_t,size_t); traceHit(seq.litLength, seq.matchLength, seq.offset); } return seq;')
$source=$source.Replace('/* blockType == blockCompressed */','{ extern void traceBegin(void*); traceBegin(dst); }')
Push-Location $Scratch
try {
    [IO.File]::WriteAllText("$PWD/trace_block.c",$source)
    $flags=@('--target=x86_64-pc-windows-msvc','/nologo','/MD','/DNDEBUG','/O2','/clang:-march=alderlake',"/I$lib","/I$lib/decompress",'/c')
    & "$Llvm/clang-cl.exe" @flags trace_block.c
    if ($LASTEXITCODE) { throw 'Decode hook compile failed' }
    if($Probe){
        & "$Llvm/clang-cl.exe" @flags "/I$lib/compress" probe_fast.c
        if ($LASTEXITCODE) { throw 'Probe compile failed' }
        $flags+='/DPROBE'
    }
    & "$Llvm/clang-cl.exe" @flags /std:c++20 /EHsc /DNOMINMAX "/Fo$out.obj" "$PSScriptRoot/trace.cpp"
    if ($LASTEXITCODE) { throw 'Trace compile failed' }
    & "$Llvm/ld.lld.exe" -flavor link /nologo /opt:ref,icf "/out:$out.exe" /incremental:no "$out.obj" @traceObjects @objectsToLink
    if ($LASTEXITCODE) { throw 'Trace link failed' }
} finally {
    Pop-Location
}

