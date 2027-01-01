// Experimental flat-data paths for the checked 195 representation.
// Only no-reference payloads can be committed in place. The first
// confirmed repeated key hands the whole frame to the original parser.
namespace flat {
#ifdef LAB_MINI
static thread_local unsigned activeFormat=0;
extern "C" __declspec(dllexport) void setMini(unsigned id){activeFormat=id;}
#endif
constexpr size_t entries=1u<<14;
struct Detector {
    uint32_t* table;
    const Byte* base;
    bool repeated(const Byte* p,uint64_t bits)const{
        while(bits){
            auto at=p+std::countr_zero(bits);
            bits&=bits-1;
            const auto key=islands::word(at);
            const auto h=key*0x9e3779b185ebca87ULL;
            auto& slot=table[h>>50];
            const auto old=slot;
            const auto tag=uint32_t(h>>9)&0xffc00000u;
            slot=tag|uint32_t(at-base+1);
            if(old && (old&0xffc00000u)==tag && islands::word(base+((old&0x3fffffu)-1))==key)
                return true;
        }
        return false;
    }
};
// The pinned xxHash header owns the stripe operations and finalization.
// Interleave a copy and optional zero-byte ballot with each regular stripe.
// Keep the special final overlapping stripe and the <241 byte path intact.
template<bool probe,unsigned method=0>
static bool transfer(Input src,Byte* dst,uint64_t& digest,Detector detector={}){
    const auto n=src.size();
    if(n<=XXH3_MIDSIZE_MAX){
        if constexpr(probe)return false;
        if(n)std::memcpy(dst,src.data(),n);
        digest=XXH3_64bits(src.data(),n);
        return true;
    }
    static_assert(XXH_STRIPE_LEN==64 && sizeof(XXH3_kSecret)==192 && XXH_SECRET_CONSUME_RATE==8);
    alignas(64) xxh_u64 acc[XXH_ACC_NB]=XXH3_INIT_ACC;
    const auto* base=src.data();
    const auto* secret=XXH3_kSecret;
#if defined(__AVX2__) || defined(_M_AVX2)
    constexpr bool stream=method==1 || method==2;
    struct Fence {~Fence(){if constexpr(method==1 || method==2)_mm_sfence();}} fence;
    auto line=[&](size_t off){
        auto d=reinterpret_cast<__m256i*>(dst+off);
        auto q=reinterpret_cast<const __m256i*>(base+off);
        _mm256_stream_si256(d,_mm256_loadu_si256(q));
        _mm256_stream_si256(d+1,_mm256_loadu_si256(q+1));
    };
#else
    constexpr bool stream=false;
    auto line=[](size_t){};
#endif
    const size_t shift=stream?(-reinterpret_cast<uintptr_t>(dst)&63u):0;
    if(shift)std::memcpy(dst,base,shift);
    size_t copied=shift;
    // Only the fully safe region is scanned in the stripe loop. The
    // remaining one or two 32-byte ballots use the original tail rule.
    size_t i=0;
    for(;n-i>1024;i+=1024){
        uint64_t masks[16];
        const Byte* p=base+i;
        const bool full=stream && n-i>=1024+shift;
        for(size_t j=0;j<16;++j){
            auto q=p+64*j;
            if constexpr(!stream && method!=4)std::memcpy(dst+i+64*j,q,64);
            else if constexpr(method==1){if(full)line(i+shift+64*j);}
#if defined(__AVX2__) || defined(_M_AVX2)
            if constexpr(method>=2){
                if(n-i>5120)_mm_prefetch(reinterpret_cast<const char*>(q+4096),_MM_HINT_T0);
            }
#endif
            XXH3_accumulate_512(acc,q,secret+8*j);
            if constexpr(probe)
                masks[j]=islands::landmarks<255>(q) | (uint64_t(islands::landmarks<255>(q+32))<<32);
        }
        XXH3_scrambleAcc(acc,secret+128);
        if(full){
            if constexpr(method==2)for(size_t j=0;j<1024;j+=64)line(i+shift+j);
            copied+=1024;
        }
        if constexpr(probe){
            for(size_t j=0;j<16;++j){
                auto bits=masks[j];
                if(j==15 && n-i<1031)bits&=0xffffffffu;
                if(bits && detector.repeated(p+64*j,bits))return false;
            }
        }
    }
    if constexpr(probe){
        for(size_t pos=i;pos+39<=n;pos+=32)
            if(detector.repeated(base+pos,islands::landmarks<255>(base+pos)))return false;
    }
    if constexpr(!stream)copied=i;
    if(method!=4 && copied<n)std::memcpy(dst+copied,base+copied,n-copied);
    XXH3_accumulate(acc,base+i,secret,(n-i-1)/64);
    XXH3_accumulate_512(acc,base+n-64,secret+128-XXH_SECRET_LASTACC_START);
    digest=XXH3_finalizeLong_64b(acc,secret,n);
    return true;
}
template<bool probe>
static bool dispatch(unsigned mode,Input s,Byte* dst,uint64_t& digest,Detector detector={}){
    switch(mode){
        case 209:return transfer<probe,1>(s,dst,digest,detector);
        case 210:return transfer<probe,2>(s,dst,digest,detector);
        case 211:return transfer<probe,3>(s,dst,digest,detector);
        default:return transfer<probe>(s,dst,digest,detector);
    }
}
#include "gaps.hpp"
#ifdef RESEARCH_CLUSTER
#include "island-cluster.inc"
#endif
template<unsigned format=0,auto ballot=islands::landmarks<255>>
static size_t seal(Input s,Output dst,std::vector<uint32_t>& table,unsigned mode,bool parallel=false){
    expect(s.size()<=limit && dst.size()>=s.size()+13);
    dst[0]=151;dst[9]=139;
    if(table.size()<entries)table.resize(entries);
    uint64_t digest=0;
    bool complete=false;
    size_t n=3+s.size();
    if(mode>=208){
        std::fill_n(table.data(),entries,0u);
        const auto method=mode<212?mode:parallel?210:211;
        complete=dispatch<true>(method,s,dst.data()+13,digest,{table.data(),s.data()});
    }
    if(complete)islands::put(dst.data()+10,0);
    else if(mode==213)n=gaps<false>(s,dst.subspan(10),table,digest);
    else if(mode==214){
#if defined(RESEARCH_GAP_SWEEP)
        if constexpr(format==4){
            switch(moveMode){
            case 1:n=gaps<true,4,ballot,2048,2>(s,dst.subspan(10),table,digest);break;
            case 2:n=gaps<true,4,ballot,2048,4>(s,dst.subspan(10),table,digest);break;
            case 3:n=gaps<true,4,ballot,2048,8>(s,dst.subspan(10),table,digest);break;
            default:n=gaps<true,4,ballot,2048>(s,dst.subspan(10),table,digest);
            }
        }else
#elif defined(RESEARCH_GAP_FIXED)
        if constexpr(format==4)n=gaps<true,4,ballot,2048>(s,dst.subspan(10),table,digest);
        else
#elif defined(RESEARCH_GAP_MOVE)
        if constexpr(format==4){
            switch(moveMode){
            case 1:n=gaps<true,4,ballot,8192>(s,dst.subspan(10),table,digest);break;
            case 2:n=gaps<true,4,ballot,4096>(s,dst.subspan(10),table,digest);break;
            case 3:n=gaps<true,4,ballot,2048>(s,dst.subspan(10),table,digest);break;
            default:n=gaps<true,4,ballot>(s,dst.subspan(10),table,digest);
            }
        }else
#endif
        n=gaps<true,format,ballot>(s,dst.subspan(10),table,digest);
        if constexpr(format)if(islands::get(dst.data()+10))dst[9]=Byte(240+format);
    }
    else{
        bool hashed=false;
        auto copy=[&](Byte* d,const Byte* p,size_t bytes){
            if(mode>=207 && bytes==s.size())hashed=transfer<false>(s,d,digest);
            else std::memcpy(d,p,bytes);
        };
        n=islands::encode<255,14,12,true>(s,dst.subspan(10),table,copy);
        if(!hashed)digest=XXH3_64bits(s.data(),s.size());
    }
    for(unsigned j=0;j<8;++j)dst[j+1]=Byte(digest>>(8*j));
    return n+10;
}
static void open(Input src,Output dst,unsigned mode){
    expect(src.size()>=13 && src.size()-13==dst.size() && dst.size()<=limit);
    uint64_t digest;
    expect(dispatch<false>(mode>=212?210:mode,src.subspan(13),dst.data(),digest));
    for(unsigned j=0;j<8;++j)expect(src[1+j]==Byte(digest>>(8*j)));
}
}
