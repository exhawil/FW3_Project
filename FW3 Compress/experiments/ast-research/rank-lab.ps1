# Isolated trusted-data decoder for the literal rank experiments.
param([string]$lib,[switch]$Head)
$source=Get-Content -Raw -LiteralPath "$lib/decompress/zstd_decompress_block.c"
function Replace-RankMarker([string]$marker,[string]$value,[int]$expected) {
    if([regex]::Matches($script:source,[regex]::Escape($marker)).Count -ne $expected){
        throw "Unexpected number of Zstd decoder hooks at $marker"
    }
    $script:source=$script:source.Replace($marker,$value)
}
$prefix=@'
static __declspec(thread) const unsigned char* rankTable;
static __declspec(thread) unsigned rankShift;
static __declspec(thread) void* rankBlock;
__declspec(dllexport) void setRankTable(const unsigned char* table,unsigned shift){
    rankTable=table;
    rankShift=shift;
}
static __inline void restoreRanks(unsigned char* op, size_t n){
    if(rankTable && n){
        unsigned prev=op==rankBlock ? 0 : op[-1];
        size_t i;
        for(i=0;i<n;++i){
            prev=rankTable[((prev>>rankShift)<<8) + op[i]];
            op[i]=(unsigned char)prev;
        }
    }
}
'@
if($Head){
    # A split within one literal run is not a new context. Track the
    # original run start across the separate leftover copy.
    $prefix=$prefix.Substring(0,$prefix.IndexOf('static __inline void restoreRanks'))+@'
static __declspec(thread) unsigned char* rankResume;
static __declspec(thread) size_t rankUsed;
static __inline void restoreRanks(unsigned char* op,size_t n){
    if(rankTable && n){
        unsigned prev=op==rankBlock ? 0 : op[-1];
        size_t i;
        size_t used=(op==rankResume)?rankUsed:0;
        size_t stop=rankShift > used ? rankShift-used : 0;
        if(n<stop)stop=n;
        for(i=0;i<stop;++i){
            prev=rankTable[(prev<<8)+op[i]];
            op[i]=(unsigned char)prev;
        }
    }
}
'@
}
Replace-RankMarker '    op = oLitEnd;' "    restoreRanks(op,sequence.litLength);`n    op = oLitEnd;" 4
Replace-RankMarker 'ZSTD_safecopyDstBeforeSrc(op, litPtr, leftoverLit);' "ZSTD_safecopyDstBeforeSrc(op, litPtr, leftoverLit);`n                    restoreRanks(op,leftoverLit);" 3
$key='    /* Decode literals section */'
Replace-RankMarker $key "    rankBlock=dst;`n$key" 1
if($Head){
    Replace-RankMarker 'rankBlock=dst;' 'rankBlock=dst; rankResume=NULL;' 1
    Replace-RankMarker 'restoreRanks(op,leftoverLit);' 'restoreRanks(op,leftoverLit); rankResume=op+leftoverLit; rankUsed=leftoverLit;' 3
}
$pos=$source.IndexOf('/* ZSTD_execSequenceEnd():')
if($pos -lt 0){throw 'Missing sequence start'}
Set-Content -LiteralPath rank_decompress.c -Encoding utf8 -Value ($source.Insert($pos,$prefix+"`n"))
