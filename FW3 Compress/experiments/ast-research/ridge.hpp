#pragma once
// 659 adapter study only. A position is a suggestion, never a match.
namespace ridge {
#if RIDGE_LAB==0
static thread_local unsigned policy=1;
extern "C" __declspec(dllexport) void ridgeSet(unsigned id){policy=id;}
#else
static constexpr unsigned policy=RIDGE_LAB;
#endif
static __forceinline unsigned threshold(){
    if(policy>=65)return policy<81?4096u:2048u;
    constexpr unsigned onset[]={4096,2048,1024,256};
    if(policy>=41)return onset[(policy-41)&3];
    return (policy>=17 && policy<25) || policy>=29?512u:4096u;
}
static __forceinline bool solo(size_t run){return policy>=9 && policy<=16 && run>=threshold();}
static __forceinline unsigned shrink(){
    if(policy>=162)return 2;
    if(policy>=130)return (policy-130)&16?0:2;
    return policy>=97?((policy-97)&16?1:2):policy>=65?(policy-65)&3u:0;
}
static __forceinline bool fraction(){return policy>=97 || (policy>=65 && !((policy-65)&8));}
static __forceinline bool bridge(){return policy>=65 && ((policy-65)&4);}
static __forceinline unsigned traversal(){
    if(policy>=65)return 0;
    if(policy>=41)return 12+(policy-41)/4;
    return policy<29?policy-25:policy-29;
}
static __forceinline __m256i scores(const BYTE* q){
    auto a=_mm256_loadu_si256((const __m256i*)q);
    auto b=_mm256_loadu_si256((const __m256i*)(q+1));
    return _mm256_xor_si256(_mm256_xor_si256(a,_mm256_add_epi8(b,b)),_mm256_set1_epi8(0x57));
}
static __forceinline __m256i minKey(__m256i x){
    auto half=_mm_min_epu8(_mm256_castsi256_si128(x),_mm256_extracti128_si256(x,1));
    auto pairs=_mm_min_epu8(half,_mm_srli_epi16(half,8));
    return _mm256_broadcastb_epi8(_mm_minpos_epu16(_mm_and_si128(pairs,_mm_set1_epi16(255))));
}
static __forceinline U32 eq(__m256i v,__m256i k){
    return U32(_mm256_movemask_epi8(_mm256_cmpeq_epi8(v,k)));
}
template<unsigned groups,bool level>
static __forceinline unsigned position(const BYTE* q){
    __m256i v[groups];
    auto low=v[0]=scores(q);
    for(unsigned j=1;j<groups;++j){
        v[j]=scores(q+32*j);
        if constexpr(!level)low=_mm256_min_epu8(low,v[j]);
    }
    auto key=level?_mm256_setzero_si256():minKey(low);
    // With level selection a low score nominates the first candidate.
    // Fall back to the final lane when the group has no such score.
    for(unsigned j=0;j<groups;++j){
        auto t=v[j];
        if constexpr(level)t=_mm256_and_si256(t,_mm256_set1_epi8(char(groups==1?0xf0:groups==2?0xf8:0xfc)));
        auto mask=eq(t,key);
        if(mask)return j*32+std::countr_zero(mask);
    }
    return groups*32-1;
}
// A mismatch can retire two table writes without entering the general
// matcher. Hand the first possible hit back without changing either slot.
// q moves by a fixed amount even when the winning lanes vary. The only
// cross-bucket constraint is the adjacent pair at lanes 31 and 0.
template<unsigned variant>
static __forceinline const BYTE* walk(const BYTE* p,const BYTE* anchor,const BYTE* end,
                                     const BYTE* frame,U32 lower,U32 last,U32* table,
                                     auto index,auto bucket,auto encode){
    constexpr unsigned span=variant>=8 && variant<12?64:32;
    constexpr bool cutoff=variant>=4 && variant<12;
    size_t delta=span-((p-anchor)&(span-1));
    if(size_t(end-p)<delta+span+8)return p+std::min<size_t>(span,end-p);
    const BYTE* q=p+delta;
    bool edge=delta==1;
    for(;;q+=span){
        unsigned lane;
        if constexpr(variant>=14){
            // Sample the same signatures at source and destination. Do
            // not force a random index write when no byte qualifies.
            constexpr unsigned bound=8u>>(variant-14);
            auto v=scores(q);
            U32 mask=eq(_mm256_and_si256(v,_mm256_set1_epi8(char(256-bound))),_mm256_setzero_si256());
            if(!mask){
                if(size_t(end-q)<2*span+8)return end;
                edge=false;
                continue;
            }
            lane=std::countr_zero(mask);
        }else lane=position<span/32,cutoff>(q);
        auto t=q+std::max(lane,unsigned(edge));
        edge=lane==span-1;
        if(end-t<12)return t;
        U64 x=MEM_readLE64(t);
        U32 pos=U32(t-frame)+1;
        U64 h=index(x),g=index(x>>8);
        auto& a=table[bucket(h)];auto& b=table[bucket(g)];
        U32 l=encode(x,h,pos),r=encode(x>>8,g,pos+1);
        U32 dl=(a^l)>>22,dr=(b^r)>>22;
        bool maybe=variant==12?!dl:((variant<12 && (variant&1))?(((dl-1)|(dr-1))>>31)!=0:(!dl|!dr));
        bool rep;
        if constexpr(variant<12 && (variant&2)){
            bool valid=last<=pos+2-lower;
            rep=valid & (U32(x>>16)==MEM_readLE32(valid?t+2-last:t));
        }else rep=last<=pos+2-lower && U32(x>>16)==MEM_readLE32(t+2-last);
        if(maybe|rep)return t;
        a=l;
        if constexpr(variant!=12)b=r;
        if(size_t(end-q)<2*span+8)return t+std::min<size_t>(span,end-t);
    }
}
// In a sparse region nominate several nearby probes from a single
// 64-byte observation. Never publish past a possible match. A dense
// interval may be shorter than a block, so decide locally.
template<unsigned variant>
static __forceinline const BYTE* pulse(const BYTE* p,const BYTE* anchor,const BYTE* end,const BYTE* frame,
                                      U32 lower,U32 last,U32* table,auto index,auto bucket,auto encode){
    auto marker=[](const BYTE* q){
        auto v=_mm256_loadu_si256((const __m256i*)q);
        return eq(_mm256_and_si256(v,_mm256_set1_epi8(63)),_mm256_setzero_si256());
    };
    auto same=[](const BYTE* q){
        constexpr unsigned lag=variant==8?4:variant==9?8:1;
        return eq(_mm256_loadu_si256((const __m256i*)q),_mm256_loadu_si256((const __m256i*)(q-lag)));
    };
    auto visit=[&](const BYTE* t){
        U64 x=MEM_readLE64(t),h=index(x),g=index(x>>8);
        U32 pos=U32(t-frame)+1;
        auto& a=table[bucket(h)];auto& b=table[bucket(g)];
        U32 l=encode(x,h,pos),r=encode(x>>8,g,pos+1);
        bool maybe=(((a^l)>>22)==0)|(((b^r)>>22)==0);
        bool rep=last<=pos+2-lower && U32(x>>16)==MEM_readLE32(t+2-last);
        if(maybe|rep)return true;
        a=l;b=r;
        return false;
    };
    if constexpr(variant>=17){
        // Fix the next base independently of the selected lane. Always
        // nominate one interior pair even in high entropy input.
        constexpr unsigned mode=variant-17;
        constexpr unsigned span=32+(mode&3)*8;
        auto bits=[&](const BYTE* q){
            if constexpr(mode<4)return marker(q);
            auto v=_mm256_loadu_si256((const __m256i*)q);
            auto y=_mm256_loadu_si256((const __m256i*)(q-8));
            auto equal=eq(v,y);
            if constexpr(mode<8)return equal|marker(q);
            if constexpr(mode<12)return equal?equal:marker(q);
            return eq(_mm256_and_si256(_mm256_xor_si256(v,y),_mm256_set1_epi8(31)),_mm256_setzero_si256());
        };
        // Lane zero is excluded to keep neighboring pairs disjoint.
        for(auto q=p+2;size_t(end-q)>=span+12;q+=span){
            U64 mask=bits(q);
            if constexpr(span>32)mask|=U64(bits(q+span-32))<<(span-32);
            U64 f=(mask&~U64(1))|(U64(1)<<(span-1));
            auto t=q+std::countr_zero(f);
            if(visit(t))return t;
            p=q+span;
        }
        return p+1;
    }
    while(end-p>=(variant==16?68:80)){
        auto q=p+4;
        U64 m=marker(q)|(U64(marker(q+32))<<32);
        if constexpr(variant<=1 || variant==16){
            p=q+std::countr_zero(m);
            if constexpr(variant==16)if(end-p<12)return p;
            if(visit(p))return p;
        }else{
            U64 f=m;
            if constexpr(variant==3)f|=U64(1)<<63;
            if constexpr(variant==4)f|=m>>3;
            if constexpr(variant==5)f|=(m>>2)|(m<<2);
            if constexpr(variant>=6 && variant<=11){
                U64 s=same(q)|(U64(same(q+32))<<32);
                if constexpr(variant==6)f|=s;
                else if constexpr(variant==10)f|=s&(s>>1);
                else if constexpr(variant==11)f|=s|(s>>2)|(s<<2);
                else f|=s&(s-1)?s|(s>>2)|(s<<2):0;
            }
            if constexpr(variant>=12){
                U64 dense=m&(m-1);
                if constexpr(variant==12)f|=dense|(dense<<2)|(dense>>2);
                if constexpr(variant==13)f|=dense?m|(m>>2)|(m<<2):0;
                if constexpr(variant==14)f|=(dense&(dense-1))?0x5555555555555555ULL:0;
                if constexpr(variant==15)f|=dense?0x1111111111111111ULL:0;
            }
            // Successive writes must be at least two bytes apart.
            unsigned next=0;
            while(f){
                auto k=unsigned(std::countr_zero(f));
                if(k>=next){
                    if(visit(q+k))return q+k;
                    next=k+2;
                }
                f&=f-1;
            }
            // At a tile boundary suppress lane zero if lane 63 was used.
            p+=64+(next==65);
        }
    }
    if constexpr(variant==16)return p+std::min<size_t>(end-p,2+size_t(p-anchor)/128);
    return p+(variant<=1?2:5);
}
// Nominate both the source and the target from bytes *inside* a
// six-byte key. A marker can't depend on the previous literal or on
// a seventh byte, which often differ at the start of a new match.
template<unsigned k>
static __forceinline U32 leadMask(const BYTE* s){
    constexpr unsigned kind=k&15;
    auto a=_mm256_loadu_si256((const __m256i*)s);
    auto zero=_mm256_setzero_si256();
    auto eq0=[&](__m256i x,unsigned mask){
        return _mm256_cmpeq_epi8(_mm256_and_si256(x,_mm256_set1_epi8(char(mask))),zero);
    };
    constexpr unsigned shift=kind<5?kind+1:kind<10?kind-4:
                              kind==10 || kind==13?1:kind==11 || kind==14?2:4;
    auto b=_mm256_loadu_si256((const __m256i*)(s+shift));
    __m256i v;
    if constexpr(kind<5)v=_mm256_cmpeq_epi8(a,b);
    else if constexpr(kind<10)v=_mm256_cmpeq_epi8(b,zero);
    else if constexpr(kind<13)v=eq0(_mm256_xor_si256(a,b),127);
    else v=eq0(_mm256_add_epi8(a,b),127);
    if constexpr(k<16)v=_mm256_or_si256(v,eq0(a,63));
    else v=_mm256_or_si256(v,eq0(a,127));
    return U32(_mm256_movemask_epi8(v));
}
template<unsigned k>
static __forceinline size_t leadStep(const BYTE* p){
    U64 bits=leadMask<k>(p+4)|(U64(leadMask<k>(p+36))<<32);
    return 4+std::countr_zero(bits);
}
struct Cursor {
    const BYTE* next=nullptr;
    unsigned lane=0;
    template<unsigned groups,bool level>
    static __forceinline size_t jump(const BYTE* p,const BYTE* end,size_t run){
        constexpr unsigned span=groups*32;
        size_t advance=span-(run&(span-1));
        if(size_t(end-p)<advance+span+8)return std::min<size_t>(span,end-p);
        return advance+position<groups,level>(p+advance);
    }
    __forceinline size_t step(const BYTE* p,const BYTE* end,size_t run,size_t base){
        if(run<threshold())return base;
        size_t n;
        switch((policy-1)%8){
            case 0:n=orbit::markerStep<23>(p,p-run,end);break;
            case 1:n=jump<1,false>(p,end,run);break;
            case 2:{
                size_t advance=32-(run&31);
                if(size_t(end-p)<advance+40)return std::min<size_t>(32,end-p);
                auto q=p+advance;
                if(q==next){next=nullptr;n=advance+lane;}
                else{
                    if(size_t(end-q)>=72){next=q+32;lane=position<1,false>(next);}
                    n=advance+position<1,false>(q);
                }
                break;
            }
            case 3:n=jump<2,false>(p,end,run);break;
            case 4:n=jump<4,false>(p,end,run);break;
            case 5:n=jump<1,true>(p,end,run);break;
            case 6:n=jump<2,true>(p,end,run);break;
            default:n=jump<4,true>(p,end,run);break;
        }
        return std::max<size_t>(2,n);
    }
};
}
