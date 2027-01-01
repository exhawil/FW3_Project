/* AST lab. The two length code maps are generated from the local
   implementation. Their input domain is exactly an unsigned 16-bit field. */
#ifndef AST_CODE_FIXED
static __declspec(thread) unsigned activeCodes;
__declspec(dllexport) void setCodes(unsigned x){activeCodes=x<=8?x:0;}
#else
#define activeCodes AST_CODE_FIXED
#endif
typedef struct { U32 count[4][3][64]; } ASTCounts;
FORCE_INLINE_TEMPLATE U32 astLength(U32 v,int match,unsigned mode){
    if(mode==1 || mode==5 || mode==7)return match?astML[v]:astLL[v];
    if(mode==2 || mode==8){
        U32 const idx=v<256?v:256+(v>>8);
        return match?astMLsmall[idx]:astLLsmall[idx];
    }
    if(mode==3){
        BYTE const a=match?astMLsmall[v&255]:astLLsmall[v&255];
        return v<256?a:ZSTD_highbit32(v)+(match?36:19);
    }
    return match?ZSTD_MLcode(v):ZSTD_LLcode(v);
}
FORCE_INLINE_TEMPLATE int astConvert(const SeqStore_t* seq, ASTCounts* bins, unsigned mode){
    const SeqDef* const p=seq->sequencesStart;
    const size_t n=(size_t)(seq->sequences-p);
    unsigned const banks=mode==7?2:4;
    size_t j=0;
    if(mode>=5)ZSTD_memset(bins,0,banks*sizeof(bins->count[0]));
#if defined(__AVX2__)
    if(mode==4){
        /* Each float conversion is exact through 24 bits. Wider offsets
           fall through to the integer loop, preserving the full domain. */
        for(;j+8<=n;j+=8){
            __m256i const x=_mm256_loadu_si256((const __m256i*)(p+j));
            __m256i const y=_mm256_loadu_si256((const __m256i*)(p+j+4));
            __m256i const groups=_mm256_castps_si256(_mm256_shuffle_ps(
                _mm256_castsi256_ps(x),_mm256_castsi256_ps(y),_MM_SHUFFLE(2,0,2,0)));
            __m256i const offsets=_mm256_permute4x64_epi64(groups,0xd8);
            if(!_mm256_testz_si256(offsets,_mm256_set1_epi32((int)0xff000000u)))break;
            {
                __m256i const exp=_mm256_srli_epi32(_mm256_castps_si256(
                    _mm256_cvtepi32_ps(offsets)),23);
                __m256i const codes=_mm256_sub_epi32(exp,_mm256_set1_epi32(127));
                __m128i const words=_mm_packus_epi32(_mm256_castsi256_si128(codes),_mm256_extracti128_si256(codes,1));
                _mm_storel_epi64((__m128i*)(seq->ofCode+j),_mm_packus_epi16(words,words));
            }
            { size_t k;for(k=j;k<j+8;++k){
                seq->llCode[k]=astLL[p[k].litLength];seq->mlCode[k]=astML[p[k].mlBase];
            } }
        }
    }
#endif
    for(;j<n;++j){
        U32 const l=astLength(p[j].litLength,0,mode),m=astLength(p[j].mlBase,1,mode);
        U32 const o=ZSTD_highbit32(p[j].offBase);
        seq->ofCode[j]=(BYTE)o;seq->llCode[j]=(BYTE)l;seq->mlCode[j]=(BYTE)m;
        if(mode>=5){
            U32 (*bank)[64]=bins->count[j&(banks-1)];
            ++bank[0][l];++bank[1][o];++bank[2][m];
        }
    }
    if(seq->longLengthType!=ZSTD_llt_none){
        int const match=seq->longLengthType==ZSTD_llt_matchLength;
        BYTE* const table=match?seq->mlCode:seq->llCode;
        size_t const pos=seq->longLengthPos;
        BYTE const replacement=match?MaxML:MaxLL;
        if(mode>=5){
            U32* const bin=bins->count[pos&(banks-1)][match?2:0];
            --bin[table[pos]];++bin[replacement];
        }
        table[pos]=replacement;
    }
    return 0;
}
static size_t astCounts(const ASTCounts* bins,unsigned kind,U32* out,U32* max,unsigned mode){
    unsigned i,peak=0;
    for(i=0;i<=*max;++i){
        U32 total=bins->count[0][kind][i]+bins->count[1][kind][i];
        if(mode!=7)total+=bins->count[2][kind][i]+bins->count[3][kind][i];
        out[i]=total;
        if(peak<total)peak=total;
    }
    while(*max && !out[*max])--*max;
    return peak;
}
