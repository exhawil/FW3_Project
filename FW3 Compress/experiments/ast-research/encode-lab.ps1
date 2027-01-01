param([string]$lib,[string]$Llvm,[int]$Stream)
$ErrorActionPreference='Stop'
$file="$lib/compress/zstd_compress_sequences.c"
if((Get-FileHash $file).Hash -ne 'B8B998B03358AD0D9EAFE62F5E738D7726CCEF463C539E201F77F6A8AC2264BD'){throw 'Review stream source'}
$text=Get-Content -LiteralPath $file -Raw
$start=$text.IndexOf('ZSTD_encodeSequences_body(')
$pos=$text.LastIndexOf('FORCE_INLINE_TEMPLATE size_t',$start)
$lo=$text.IndexOf('for (n=nbSeq-2 ; n<nbSeq ; n--)',$start)
$end=$text.IndexOf('}   }',$text.IndexOf('DEBUGLOG(7, "remaining space',$lo))
if($pos -lt 0 -or $start -le $pos -or $lo -le $start -or $end -le $lo){throw 'Stream loop anchors'}
$header=Get-Content "$PSScriptRoot/encode-stream.inc" -Raw
if($Stream -gt 0){$header="#define AST_STREAM_FIXED $Stream"+[Environment]::NewLine+$header}
$native=$text.Substring($lo,$end-$lo+1)
$cases=foreach($i in 1..8){
    if($Stream -gt 0 -and $i -ne $Stream){continue}
    "case $i : for(n=nbSeq-2;n<nbSeq;--n){astWrite(&blockStream,&stateOffsetBits,&stateMatchLength,&stateLitLength,sequences[n],ofCodeTable[n],mlCodeTable[n],llCodeTable[n],$i);} break;"
}
# From 7 carried bits plus 89 new bits, each iteration can advance
# at most 12 bytes. Leave endPtr's full register slack intact.
$work=@"
if(!MEM_64bits() || (astStream>=5 && nbSeq-1>(size_t)(blockStream.endPtr-blockStream.ptr)/12)){
    $native
}else switch(astStream){$cases default:{ $native } break;}
"@
$text=$text.Remove($lo,$native.Length).Insert($lo,$work).Insert($pos,$header+[Environment]::NewLine)
Set-Content -LiteralPath ast_stream.c -Value $text -Encoding ascii
& "$Llvm/clang-cl.exe" --target=x86_64-pc-windows-msvc /nologo /MD /DNDEBUG /O2 /clang:-O3 /clang:-march=alderlake /clang:-flto=full /Gy /Gw "/I$lib" "/I$lib/compress" /c ast_stream.c
if($LASTEXITCODE){throw 'Stream compile'}
