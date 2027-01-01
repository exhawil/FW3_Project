param([string]$lib,[string]$Llvm,[int]$Codes)
$ErrorActionPreference='Stop'
$file="$lib/compress/zstd_compress.c"
if((Get-FileHash $file).Hash -ne '2631112B3D7AE2112AF9342F649A25B8ECE326967AC26C1290BB74FB6474A413'){throw 'Review compression source'}
$text=Get-Content -LiteralPath $file -Raw
$native=Get-Content -LiteralPath "$lib/compress/zstd_compress_internal.h" -Raw
$begin=$text.IndexOf('ZSTD_buildSequencesStatistics(',$text.IndexOf('static ZSTD_symbolEncodingTypeStats_t'))
$pos=$text.LastIndexOf('static ZSTD_symbolEncodingTypeStats_t',$begin)
if($pos -lt 0){throw 'Statistics anchor'}
$head=foreach($name in 'LL','ML'){
    $pattern='BYTE '+$name+'_Code\[\d+\]\s*=\s*\{([^}]+)\}'
    $low=[regex]::Match($native,$pattern).Groups[1].Value.Split(',') -as [int[]]
    $delta=if($name -eq 'LL'){19}else{36}
    if($low.Count -ne $(if($name -eq 'LL'){64}else{128})){throw 'Length map'}
    $map=[byte[]]::new(65536)
    [array]::Copy([byte[]]$low,$map,$low.Length)
    for($k=$low.Length;$k -lt $map.Length;$k*=2){
        $value=[byte]($delta+[math]::Round([math]::Log($k,2)))
        [array]::Fill[byte]($map,$value,$k,$k)
    }
    $short=$map[0..255]+@(foreach($i in 0..255){$map[$i*256]})
    "static const BYTE ast$($name)small[512]={"+($short -join ',')+"};"
    "static const BYTE ast$($name)[65536]={"+($map -join ',')+"};"
}
$header=($head -join [Environment]::NewLine)+[Environment]::NewLine+(Get-Content "$PSScriptRoot/encode-codes.inc" -Raw)
if($Codes -gt 0){$header="#define AST_CODE_FIXED $Codes"+[Environment]::NewLine+$header}
$variants=foreach($i in 1..8){
    if($Codes -gt 0 -and $Codes -ne $i){continue}
    "case $i : stats.longOffsets=astConvert(seqStorePtr,&bins,$i);break;"
}
$work="ASTCounts bins;unsigned const how=MEM_64bits()?activeCodes:0; switch(how){$variants default:stats.longOffsets=ZSTD_seqToCodes(seqStorePtr);break;}"
$text=$text.Replace('stats.longOffsets = ZSTD_seqToCodes(seqStorePtr);',$work)
$kind=0
foreach($table in 'll','of','ml'){
    $needle='HIST_countFast_wksp\(\s*countWorkspace, &max, '+$table+'CodeTable, nbSeq, entropyWorkspace, entropyWkspSize\)'
    $matchesFound=[regex]::Matches($text,$needle)
    if($matchesFound.Count -ne 1){throw 'Histograms'}
    $text=$text.Insert($matchesFound[0].Index,"how>=5?astCounts(&bins,$kind,countWorkspace,&max,how):")
    $kind++
}
$text=$text.Insert($pos,$header+[Environment]::NewLine)
Set-Content -LiteralPath ast_codes.c -Value ('#include <immintrin.h>'+[Environment]::NewLine+$text) -Encoding ascii
& "$Llvm/clang-cl.exe" --target=x86_64-pc-windows-msvc /nologo /MD /DNDEBUG /O2 /clang:-O3 /clang:-march=alderlake /clang:-flto=full /Gy /Gw "/I$lib" "/I$lib/compress" /c ast_codes.c
if($LASTEXITCODE){throw 'Code map compile'}
