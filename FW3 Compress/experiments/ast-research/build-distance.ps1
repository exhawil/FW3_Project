param(
    [Parameter(Mandatory)][string]$Llvm,
    [Parameter(Mandatory)][string]$Lzbench,
    [Parameter(Mandatory)][string]$Objects,
    [Parameter(Mandatory)][string]$Scratch
)
$ErrorActionPreference='Stop'
$lib=(Resolve-Path "$Lzbench/lz+entropy/zstd/lib").Path
$stock=Get-ChildItem -LiteralPath $Objects -Filter *.obj |
    Where-Object Name -NotIn @('lzbench.obj','rivals.obj','threadpool.obj','zstd_decompress_block.obj','zstd_compress.obj','zstd_compress_sequences.obj') |
    ForEach-Object FullName
function Update-Source([ref]$code,$from,$to,$count=1){
    if ($code.Value.Split([string[]]@($from),[StringSplitOptions]::None).Length -ne $count+1) { throw "Unexpected occurrence count for $from" }
    $code.Value=$code.Value.Replace($from,$to)
}
$decl="extern unsigned labCode(unsigned,unsigned,unsigned);extern unsigned labBits(unsigned);extern unsigned labValue(unsigned,unsigned,unsigned);extern void labStart(void);extern unsigned labDistance(unsigned,unsigned);`n"
$c=[IO.File]::ReadAllText("$lib/compress/zstd_compress.c")
$s=[IO.File]::ReadAllText("$lib/compress/zstd_compress_sequences.c")
$d=[IO.File]::ReadAllText("$lib/decompress/zstd_decompress_block.c")
Update-Source ([ref]$c) 'U32 const ofCode = ZSTD_highbit32(sequences[u].offBase);' 'U32 const ofCode = labCode(sequences[u].offBase,ZSTD_highbit32(sequences[u].offBase),u);'
Update-Source ([ref]$s) 'BIT_addBits(&blockStream, sequences[nbSeq-1].offBase, ofCodeTable[nbSeq-1]);' 'BIT_addBits(&blockStream, labValue(ofCodeTable[nbSeq-1],sequences[nbSeq-1].offBase,(unsigned)nbSeq-1), labBits(ofCodeTable[nbSeq-1]));'
Update-Source ([ref]$s) 'U32  const ofBits = ofCode;' 'U32  const ofBits = labBits(ofCode);'
Update-Source ([ref]$s) 'BIT_addBits(&blockStream, sequences[n].offBase, ofBits);' 'BIT_addBits(&blockStream, labValue(ofCode,sequences[n].offBase,(unsigned)n), ofBits);'
Update-Source ([ref]$d) '/* blockType == blockCompressed */' 'labStart();'
Update-Source ([ref]$d) 'U32 const ofBase = ofDInfo->baseValue;' 'U32 const labSymbol=ofDInfo->nbAdditionalBits; U32 const ofBase = labSymbol<23?ofDInfo->baseValue:0;' 2
Update-Source ([ref]$d) 'BYTE const ofBits = ofDInfo->nbAdditionalBits;' 'BYTE const ofBits = (BYTE)labBits(labSymbol);' 2
Update-Source ([ref]$d) 'offset = ofBase + BIT_readBitsFast(&seqState->DStream, ofBits/*>0*/);' 'offset = labDistance(labSymbol,ofBase + BIT_readBitsFast(&seqState->DStream, ofBits/*>0*/));' 2
Push-Location $Scratch
try {
    [IO.File]::WriteAllText("$PWD/distance_compress.c",$decl+$c)
    [IO.File]::WriteAllText("$PWD/distance_seq.c",$decl+$s)
    [IO.File]::WriteAllText("$PWD/distance_decode.c",$decl+$d)
    $flags=@('--target=x86_64-pc-windows-msvc','/nologo','/MD','/DNDEBUG','/O2','/clang:-O3','/clang:-march=alderlake','/clang:-flto=full','/Gy','/Gw',"/I$lib", "/I$lib/compress","/I$lib/decompress",'/c')
    & "$Llvm/clang-cl.exe" @flags distance_compress.c distance_seq.c distance_decode.c
    if ($LASTEXITCODE) { throw 'Hooks failed' }
    & "$Llvm/clang-cl.exe" @flags /std:c++20 /EHsc /DNOMINMAX "$PSScriptRoot/distance.cpp"
    if ($LASTEXITCODE) { throw 'Bench compile failed' }
    & "$Llvm/ld.lld.exe" -flavor link /nologo '/opt:ref,icf,lldlto=3' /out:distance.exe /incremental:no distance.obj distance_compress.obj distance_seq.obj distance_decode.obj @stock
    if ($LASTEXITCODE) { throw 'Link failed' }
    & .\distance.exe
    if ($LASTEXITCODE) { throw 'Roundtrip failed' }
} finally {
    Pop-Location
}

