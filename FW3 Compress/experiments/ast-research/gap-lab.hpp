#pragma once
// Slots lab. Read the actual post-miss table, never change the walk.
namespace gapLab {
// The last byte of P+2 is already in the word at P. Both the probe
// and its insertion must choose the same offset for these policies.
template<unsigned id>
static inline unsigned tail(U64 word){
    const unsigned hi=unsigned(word>>56);
    if constexpr(id==730)return 1+unsigned(hi<=1);
    if constexpr(id==731)return 1+unsigned(hi<=3);
    if constexpr(id==732)return 1+unsigned(hi<=15);
    if constexpr(id==733)return 1+unsigned(BYTE(hi+1)<=1);
    if constexpr(id==734)return 1+unsigned(BYTE(hi+1)<=4);
    if constexpr(id==735)return 1+unsigned(U16(word>>48)==0);
    if constexpr(id==736)return 1+unsigned(hi==0 && BYTE(word>>48)!=0);
    if constexpr(id==737)return 1+unsigned(BYTE(hi+16)<32);
    return 1+unsigned(hi==0);
}
// Each frame starts on the standard matcher. A sparse previous block
// can spend fewer probes looking for the next region of redundancy.
static thread_local bool sparse=false;
struct History {
    size_t total=0,raw=0;
    unsigned streak=0;
    template<unsigned id>
    bool update(size_t n,size_t literals,size_t commands){
#ifdef RIDGE_LAB
        if constexpr(id==715){
            if(ridge::fraction()){
                total+=n;raw+=literals;
                return 4*raw>=3*total && 4*literals>=3*n;
            }
        }
#endif
        if constexpr(id<750)return commands*(id==716?64:id==717?256:128)<n;
        // A low command count can mean long successful matches.
        // Include the trailing literals that have not been copied yet.
        total+=n;
        raw+=literals;
        const bool mostlyRaw=4*literals>=3*n;
        streak=mostlyRaw?streak+1:0;
        if constexpr(id<=752)return mostlyRaw && commands*128<n;
        if constexpr(id<=755)return 16*literals>=15*n && commands*128<n;
        if constexpr(id<=758)return 4*raw>=3*total && mostlyRaw;
        return streak>=2;
    }
};
static thread_local History history;
template<unsigned id>
static inline size_t marker(const BYTE* p,const BYTE* end,size_t run,size_t base){
#ifdef ISLAND_PROBE
    if constexpr(id==715){
        if(run<4096)return base;
        // Both p and p+1 are published by the two-slot parser.
        return std::max<size_t>(2,orbit::markerStep<23>(p,p-run,end));
    }
#endif
    constexpr unsigned threshold=id==712?128:id==713?512:id==714?1024:(id==715 || id>=738)?64:256;
    if(run<threshold || end-p<68)return base;
    constexpr unsigned mask=(id==706 || id==748 || id>=759)?31:(id==708 || id==749)?127:id==709?255:63;
    constexpr unsigned offset=id==710?16:id==711?8:4;
    if(end-p<offset+64)return base;
    const BYTE* t=p+offset;
#if defined(__AVX2__) || defined(_M_AVX2)
    auto bits=[](const BYTE* at){
        auto v=_mm256_loadu_si256((const __m256i*)at);
        auto y=_mm256_and_si256(v,_mm256_set1_epi8(char(mask)));
        return unsigned(_mm256_movemask_epi8(_mm256_cmpeq_epi8(y,_mm256_setzero_si256())));
    };
    U64 flags=bits(t)|(U64(bits(t+32))<<32);
#else
    U64 flags=0;
    for(unsigned i=0;i<64;++i)flags|=U64(!(t[i]&mask))<<i;
#endif
    return offset+std::countr_zero(flags);
}
// On long literal runs, step to the next content marker. Vector loads
// never extend past the current block. A marker only nominates a probe,
// and the normal six-byte test still decides every direct match.
template<unsigned id>
static inline size_t longStep(const BYTE* p,const BYTE* end,size_t run,size_t base){
    if constexpr(id>=702){
        constexpr unsigned shift=id==702?6:id==703?5:id==704?4:3;
        return 2+(run>>shift);
    }
    constexpr unsigned threshold=id==698?64:id==699?256:128;
    if(run<threshold || end-p<37)return base;
    constexpr unsigned mask=id==694?7:id==695?15:id==697?63:31;
    constexpr unsigned limit=id==701?4:1;
    for(unsigned i=0;i<limit;++i){
        size_t dist=4+i*32;
        if(size_t(end-p)<dist+33)return dist;
        auto t=p+dist;
#if defined(__AVX2__) || defined(_M_AVX2)
        auto v=_mm256_loadu_si256((const __m256i*)t);
        if constexpr(id==700)v=_mm256_xor_si256(v,_mm256_loadu_si256((const __m256i*)(t+1)));
        auto masked=_mm256_and_si256(v,_mm256_set1_epi8(char(mask)));
        unsigned hits=unsigned(_mm256_movemask_epi8(_mm256_cmpeq_epi8(masked,_mm256_setzero_si256())));
#else
        unsigned hits=0;
        for(unsigned j=0;j<32;++j)hits|=unsigned(((t[j]^(id==700?t[j+1]:0))&mask)==0)<<j;
#endif
        if(hits)return dist+std::countr_zero(hits);
    }
    return 4+32*limit;
}
template<unsigned id>
static inline unsigned right(U64 p){
    // The left key always starts at P. Choose P+1 or P+2 without
    // feeding a load dependency back into the next step.
    auto y=p>>8;
    if constexpr(id==682)return 1+unsigned(BYTE(y>>8)==0);
    if constexpr(id==683)return 1+unsigned(BYTE(y)!=0);
    if constexpr(id==684)return 1+unsigned(BYTE(y)>BYTE(y>>8));
    if constexpr(id==685)return 1+unsigned(BYTE(y)<BYTE(y>>8));
    if constexpr(id==686)return 1+unsigned(U16(y>>8)==0);
    if constexpr(id==687)return 1+unsigned(BYTE(y>>48)==0);
    if constexpr(id==688)return 1+unsigned(BYTE(y>>40)!=0);
    if constexpr(id==689)return 1+unsigned(BYTE(y>>40)>BYTE(y>>48));
    if constexpr(id==690)return 1+unsigned(BYTE(y>>16)==0);
    if constexpr(id==691)return 1+unsigned(BYTE(y>>24)==0);
    if constexpr(id==692)return 1+unsigned(BYTE(y>>32)==0);
    if constexpr(id==693)return 1+unsigned(BYTE(y>>40)==0);
    return 1;
}
// Select the next pair from bytes already loaded for this probe.
// Both a prior occurrence and a later copy can converge on the same
// content boundary even if their preceding literal runs differ.
template<unsigned id>
static inline size_t stride(U64 x){
    U64 key=x>>16;
    auto firstZero=[](U64 v){
        constexpr U64 lo=0x0101010101010101ULL;
        return (v-lo)&~v&(lo<<7);
    };
    if constexpr(id==670)return 2+(BYTE(key)!=0);
    if constexpr(id==671)return 2+(U16(key)!=0);
    if constexpr(id==672)return 2+(U16(key>>16)!=0);
    if constexpr(id==673)return 2+!(firstZero(key)&0xffffffffffffULL);
    if constexpr(id==674)return 2+2*(BYTE(key)!=0);
    if constexpr(id==675)return 2+2*(U16(key>>16)!=0);
    if constexpr(id==676)return 3+!U32(firstZero(key));
    if constexpr(id==677)return 2+2*!U32(firstZero(key));
    if constexpr(id==678 || id==679){
        // Clip a byte scan at +4 or +5. Only the first set byte is used.
        constexpr unsigned limit=id==678?2:3;
        return 2+std::countr_zero(firstZero(key)|(U64(1)<<(8*limit)))/8;
    }
    if constexpr(id==680)return 2+(BYTE(key)!=0)+(BYTE(key>>8)!=0);
    if constexpr(id==681)return 2+unsigned(BYTE(key)>BYTE(key>>8))+unsigned(BYTE(key)>BYTE(key>>16));
    return 3;
}
struct Bin {
    U64 probes,misses,tested,found,nearHits,extended,covered,partial,room,good,bytes,bits;
};
struct Pending {
    Bin* bin;
    U32 begin,end,price;
};
struct Counts {
    Bin rows[2][8][8];
};
struct Audit {
    Counts count{};
    std::vector<Pending> pending;
    static unsigned band(size_t length){
        return length==0?0:length<4?1:length<8?2:length<16?3:
               length<32?4:length<64?5:length<128?6:7;
    }
    static unsigned kind(const BYTE* p){
        unsigned zeros=0;
        bool ff=false,same=false;
        for(unsigned i=0;i<6;++i){
            zeros+=p[i]==0;ff|=p[i]==255;
            if(i)same|=p[i]==p[i-1];
        }
        return zeros>2?7:zeros==2?6:zeros==1?(p[0]==0?5:4):
               ff?3:same?2:(p[0]&128)?1:0;
    }
    void close(U32 limit){
        for(auto a:pending){
            auto& v=*a.bin;
            if(limit<=a.begin){++v.covered;continue;}
            if(limit<a.end)++v.partial;
            else ++v.room;
            U32 n=(limit<a.end?limit:a.end)-a.begin;
            if(n>=6 && 6*n>a.price){
                ++v.good;v.bytes+=n;v.bits+=6*n-a.price;
            }
        }
        pending.clear();
    }
};
#if !defined(WALK_FIXED) || WALK_FIXED==669
static thread_local Audit audit;
extern "C" __declspec(dllexport) size_t gapCounts(void* dest,size_t n){
    auto& a=audit;
    if(n!=sizeof(a.count) || !a.pending.empty())return 0;
    ZSTD_memcpy(dest,&a.count,n);a.count={};return n;
}
#endif
}
