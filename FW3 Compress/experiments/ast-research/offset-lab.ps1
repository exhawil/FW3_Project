# Standalone x64 lab. Invoke from the disposable bench directory
# after building the regular WalkFixed 654 / DecodeLoop 15 objects.
param([string]$Llvm,[string]$Lzbench,[string]$Objects,[int]$Run,[int]$Fixed=0,[switch]$Fused)
$ErrorActionPreference='Stop'
$lib="$Lzbench/lz+entropy/zstd/lib"
$src=$PSScriptRoot
if($Fixed -lt 0 -or $Fixed -gt 120){throw 'Unsupported fixed map'}
$opts=@('/nologo','/MD','/DNDEBUG','/O2','/clang:-O3','/clang:-march=alderlake','/clang:-flto=full','/Gy','/Gw',"/I$src","/I$lib","/DAST_DISTANCE_FIXED=$Fixed")
function Replace-OffsetAnchor([string]$Text,[string]$Key,[string]$Body){
    if($Text.IndexOf($Key) -lt 0 -or $Text.IndexOf($Key) -ne $Text.LastIndexOf($Key)){throw "Ambiguous hook $Key"}
    return $Text.Replace($Key,$Body)
}
$head=@'
#include "offset-map.h"
#if AST_DISTANCE_FIXED
#define AST_MAP AST_DISTANCE_FIXED
#else
extern __declspec(thread) unsigned astDistanceMode;
#define AST_MAP astDistanceMode
#endif
'@
$enc=Get-Content -Raw -LiteralPath "$lib/compress/zstd_compress.c"
$anchor='/* encode sequences and literals */'
$index=$enc.IndexOf($anchor,$enc.IndexOf('ZSTD_compressBlock_internal(ZSTD_CCtx* zc,'))
if($index -lt 0){throw 'No encoder hook'}
$hook=@'
    if(AST_MAP){
        SeqStore_t* const store=&zc->seqStore;
        U32 reps[3];
        SeqDef* s;
        ZSTD_memcpy(reps,zc->blockState.prevCBlock->rep,sizeof(reps));
        for(s=store->sequencesStart;s<store->sequences;++s){
            U32 const code=s->offBase;
            U32 const zero=!s->litLength && !(store->longLengthType==ZSTD_llt_literalLength &&
                store->longLengthPos==(U32)(s-store->sequencesStart));
            if(code>3)s->offBase=3+astDistance(AST_MAP,0,code-3,reps[0],reps[1],reps[2]);
            ZSTD_updateRep(reps,code,zero);
        }
    }
'@
$enc=$enc.Insert($index,$hook)
$pair='paired.obj'
if($Fused){
    if(!$Fixed){throw 'The fused parser requires a fixed map'}
    $pos=$enc.IndexOf('{   const size_t bss = ZSTD_buildSeqStore(zc, src, srcSize);',$enc.IndexOf('ZSTD_compressBlock_internal(ZSTD_CCtx* zc,'))
    if($pos -lt 0 -or $pos -ge $index){throw 'Missing sequence setup'}
    $enc=$enc.Insert($pos,'astFused=0; ')
    $enc='__declspec(thread) unsigned astFused;'+[Environment]::NewLine+$enc.Replace('if(AST_MAP){','if(AST_MAP && !astFused){')
    $parser=Get-Content -Raw -LiteralPath "$src/slot.hpp"
    $parser=Replace-OffsetAnchor $parser 'U32 r0=rep[0],r1=rep[1],r2=rep[2];' 'astFused=1;
    U32 r0=rep[0],r1=rep[1],r2=rep[2];'
    $parser=Replace-OffsetAnchor $parser 'code=OFFSET_TO_OFFBASE(distance);' 'code=OFFSET_TO_OFFBASE(astDistance(AST_DISTANCE_FIXED,0,distance,r0,r1,r2));'
    Set-Content offset-slot.hpp -Encoding utf8 -Value $parser
    $cpp=Get-Content -Raw -LiteralPath "$src/paired.cpp"
    $cpp=Replace-OffsetAnchor $cpp '#include "slot.hpp"' '#include "offset-map.h"
extern "C" __declspec(thread) unsigned astFused;
#include "offset-slot.hpp"'
    Set-Content offset-pair.cpp -Encoding utf8 -Value $cpp
    & "$Llvm/clang-cl.exe" --target=x86_64-pc-windows-msvc @opts /DLAB_SEGMENTS /DLAB_WALK /DWALK_FIXED=654 /I. /std:c++20 /c offset-pair.cpp
    if($LASTEXITCODE){throw 'Fused parser failed'}
    $pair='offset-pair.obj'
}
Set-Content offset-writer.c -Encoding ascii -Value ($head+[Environment]::NewLine+$enc)
$dec=Get-Content -Raw -LiteralPath decode15.c
$dec=Replace-OffsetAnchor $dec '                prevOffset2 = prevOffset1;' '                offset=astDistance(AST_MAP,1,(U32)offset,(U32)prevOffset0,(U32)prevOffset1,(U32)prevOffset2);
                prevOffset2 = prevOffset1;'
$dec=Replace-OffsetAnchor $dec '                seqState->prevOffset[2] = seqState->prevOffset[1];' '                offset=astDistance(AST_MAP,1,(U32)offset,(U32)seqState->prevOffset[0],(U32)seqState->prevOffset[1],(U32)seqState->prevOffset[2]);
                seqState->prevOffset[2] = seqState->prevOffset[1];'
$dec=Replace-OffsetAnchor $dec 'size_t const value=of.baseValue+low;' 'size_t const value=ol>1?astDistance(AST_MAP,1,(U32)(of.baseValue+low),(U32)a,(U32)b,(U32)c):of.baseValue+low;'
if($Fixed -ge 79){
    # Apply the ordinary correction in the decoding table, outside
    # the per-command loop. Only the reserved values use a predictor.
    $cut=5+(($Fixed-79)%6)
    $base=(1 -shl $cut)-3
    $width=if($Fixed -ge 115){24}elseif($Fixed -ge 103){16}else{4 -shl [int][math]::Floor(($Fixed-79)/6)}
    $full=$width -eq (1 -shl $cut)
    if(!$full -and $width -ge $base){throw 'Invalid bias'}
    $lo=if($full){$base+1}else{$base}
    $at=$dec.IndexOf('static const ZSTD_seqSymbol OF_defaultDTable')
    $end=$dec.IndexOf('};',$at)
    if($at -lt 0 -or $end -le $at){throw 'Missing offset table'}
    $old=$dec.Substring($at,$end-$at)
    $changed=[regex]::Replace($old,'(\{\s*\d+,\s*\d+,\s*\d+,\s*)(\d+)(\})',{
        param($m)
        $v=[int]$m.Groups[2].Value
        if($v -ge $lo){$v-=$width}
        $m.Groups[1].Value+$v+'}'
    })
    $values=@(0,1,1)
    foreach($i in 3..31){
        $v=([long]1 -shl $i)-3
        if($v -ge $lo){$v-=$width}
        $values+=$v
    }
    $changed="static const U32 astBias[32]={"+($values -join ',')+"};"+[Environment]::NewLine+$changed
    $dec=Replace-OffsetAnchor $dec $old $changed
    $dec=Replace-OffsetAnchor $dec 'OF_base, OF_bits,' 'astBias, OF_bits,'
    if($full){
        $dec=$dec.Replace('offset=astDistance(AST_MAP,1,(U32)offset,',"if(UNLIKELY(ofBits==$cut))offset=astDistance(AST_MAP,1,(U32)offset,")
    }else{
    $dec=$dec.Replace('offset=astDistance(AST_MAP,1,(U32)offset,',"if(UNLIKELY(ofBits==$cut && offset<$base))offset=astDistance(AST_MAP,1,(U32)offset+$width,")
    }
    $dec=Replace-OffsetAnchor $dec 'ol>1?astDistance(AST_MAP,1,(U32)(of.baseValue+low),' "UNLIKELY(ol==$cut && low<$width)?astDistance(AST_MAP,1,(U32)low+$base,"
}
Set-Content offset-reader.c -Encoding ascii -Value ($head+[Environment]::NewLine+$dec)
$gate=Get-Content -Raw -LiteralPath "$src/gate.cpp"
$gate=Replace-OffsetAnchor $gate 'FWEXPORT int64_t ac(' '@@OFFSET_DEF@@
FWEXPORT int64_t ac('
$gate=Replace-OffsetAnchor $gate '@@OFFSET_DEF@@' @'
extern "C" {
__declspec(thread) unsigned astDistanceMode;
static __declspec(thread) unsigned encoderChoice=AST_DISTANCE_FIXED;
#if !AST_DISTANCE_FIXED
FWEXPORT void setDistance(unsigned id){encoderChoice=id;}
#endif
}
'@
$gate=Replace-OffsetAnchor $gate 'return filtered::pack(parser,' 'if(encoderChoice>122 || cap<2)return 0;
        astDistanceMode=encoderChoice;
        if(encoderChoice){*out++=char(encoderChoice);--cap;}
        return size_t(encoderChoice!=0)+filtered::pack(parser,'
$gate=Replace-OffsetAnchor $gate 'Input s{(Byte*)in,n};Output dst{(Byte*)out,cap};' 'unsigned id=Byte(in[0]);
        if(id>=1 && id<=122){
            if(AST_DISTANCE_FIXED && id!=AST_DISTANCE_FIXED)return 0;
            astDistanceMode=id;++in;--n;
        }else{
            if(AST_DISTANCE_FIXED)return 0;
            astDistanceMode=0;
        }
        Input s{(Byte*)in,n};Output dst{(Byte*)out,cap};'
Set-Content offset-gate.cpp -Encoding utf8 -Value $gate
foreach($name in 'writer','reader'){
    & "$Llvm/clang-cl.exe" --target=x86_64-pc-windows-msvc @opts "/I$lib/compress" "/I$lib/decompress" /c "offset-$name.c"
    if($LASTEXITCODE){throw "Compile $name"}
}
& "$Llvm/clang-cl.exe" --target=x86_64-pc-windows-msvc @opts /DSEALED_GATE /DFUSED_GATE /DSTREAM_GATE /DSHORT_PARSER=573 /DLAB_SEGMENTS /DLAB_WALK /DWALK_FIXED=654 /I. "/I$src/../../build/_deps/engine_xxhash-src" /std:c++20 /EHsc /DNOMINMAX /c offset-gate.cpp
if($LASTEXITCODE){throw 'Compile gate'}
$inputs=Get-ChildItem -LiteralPath $Objects -Filter *.obj | Where-Object Name -NotIn @('lzbench.obj','rivals.obj','threadpool.obj','zstd_fast.obj','zstd_preSplit.obj','zstd_compress.obj','zstd_decompress_block.obj')|ForEach-Object FullName
if($inputs.Count -ne 24){throw 'Unexpected object count'}
& "$Llvm/ld.lld.exe" -flavor link /nologo '/opt:ref,icf,lldlto=3' /dll "/out:encode$Run.dll" /incremental:no offset-gate.obj $pair dispatch.obj offset-writer.obj offset-reader.obj @inputs
if($LASTEXITCODE){throw 'Offset link failed'}
