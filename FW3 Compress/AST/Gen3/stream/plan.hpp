#pragma once
#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <cstring>
#include <span>
#include <stdexcept>
#include <vector>
#if defined(__AVX2__) || defined(_M_AVX2)
#include <immintrin.h>
#endif

namespace ast3 {
using B=uint8_t;
using U=uint32_t;
using View=std::span<const B>;
using Out=std::span<B>;
constexpr size_t frame=4u<<20,page=4096,room=frame+frame/8;
static_assert(std::endian::native==std::endian::little);
inline void need(bool good){if(!good)throw std::runtime_error("invalid Gen3 frame");}
template<class T> inline T get(const B* s){T v;std::memcpy(&v,s,sizeof v);return v;}
template<class T> inline void put(B* s,T v){std::memcpy(s,&v,sizeof v);}
inline U load(const B* s){return get<U>(s);}
inline uint64_t key(const B* p){return get<uint64_t>(p);}
enum Kind:B {Duo,Raw,Cycle,Linear,Pages,Repair,Direct,Linked,Bundle,Short,DiffMap=12,Shrink=14,Past=15,PastMany=16,Strata=17};
inline bool pastKind(B kind){return kind==Past || kind==PastMany;}
inline bool linkedKind(B kind){return kind==Linked || kind==Bundle;}
struct Plan {
    Kind kind=Duo;
    U param=0,weight=0;
    bool inspect=false;
};
// Cheap queue estimate. Include byte order and local lag correlations.
// Never make a lossless substitution based on the observations alone.
inline U weight(View x){
    if(x.size()<64)return U(x.size());
    unsigned hits=0;
    for(unsigned i=0;i<5;++i){
        auto p=x.data()+i*(x.size()-64)/4;
        for(size_t j=0;j<64;j+=8){
            const auto a=key(p+j);
            hits+=!(a&0x8080808080808080ULL) || !(a&0xff00) || !(a&0xff000000000000ULL);
        }
    }
    return U(x.size())*(1+std::min(20u,hits));
}
// Match the high-nibble statistic used by Duo when routing to its
// sparse-match path. Sample exactly the same windows on each prospective part.
inline U spread(View x){
    need(x.size()>=128);
    U hist[16]{};
    for(size_t i=0;i<16;++i){
        auto p=x.data()+i*(x.size()-128)/15;
        for(U j=0;j<128;++j)++hist[p[j]>>4];
    }
    U score=0;
    for(auto v:hist){int delta=int(v)-128;score+=U(delta*delta);}
    return score;
}
template<size_t count> inline U regionalSignal(View x){
    static_assert(count==4 || count==16);
    need(x.size()>=128);
    unsigned hits=0;
    for(size_t i=0;i<count;++i){
        auto p=x.data()+(count==4?i*(x.size()/4):i*(x.size()-128)/15);
#if defined(__AVX2__) || defined(_M_AVX2)
        auto a=_mm256_loadu_si256((const __m256i*)p);
        auto b=_mm256_loadu_si256((const __m256i*)(p+4));
        auto mask=_mm256_or_si256(_mm256_cmpeq_epi8(a,b),_mm256_cmpeq_epi8(a,_mm256_setzero_si256()));
        hits+=std::popcount(U(_mm256_movemask_epi8(mask)));
#else
        for(size_t k=0;k<32;++k)hits+=!p[k]||p[k]==p[k+4];
#endif
    }
    return hits;
}
struct Region{size_t begin=0,end=0;};
constexpr size_t grain=256u<<10;
inline Region regionalCut(View x){
    size_t count=x.size()/grain;
    if(count<4 || x.size()>frame || weight(x)>=12*x.size())return {};
    U top=0;size_t at=0;
    // Four probes per cell. Only strong zero or four-byte-lag signals
    // warrant additional samples.
    for(size_t i=0;i<count;++i){
        auto cell=x.subspan(i*grain,grain);
        if(regionalSignal<4>(cell)<4)continue;
        U v=regionalSignal<16>(cell);
        if(v>top){at=i;top=v;}
    }
    if(top<24 || spread(x)>=8192)return {};
    auto score=spread(x.subspan(at*grain,grain));
    if(score<131072)return {};
    size_t l=at,r=at+1;
    if(l && regionalSignal<16>(x.subspan((l-1)*grain,grain))>=24)--l;
    if(r<count && regionalSignal<16>(x.subspan(r*grain,grain))>=24)++r;
    return {l*grain,x.size()-r*grain<grain/2?x.size():r*grain};
}
inline Plan probe(View x){
    const size_t n=x.size();
    if(n<64)return {Raw,0,U(n)};
    auto p=x.data();
    Plan r{};
    // Probe a few adjacent page pairs in each region. Uniform histograms
    // are not evidence against exact copies. Ignore constant page headers.
    if(n>=page*2){
        size_t count=n/page;
        for(size_t t=0;t<8 && !r.inspect;++t){
            size_t j=(count-2)*t/7;
            auto q=p+j*page+192;
            r.inspect=key(q)!=key(q+8) && key(q)==key(q+page) && key(q+16)==key(q+page+16);
        }
    }
    U step=load(p+4)-load(p);
    if(n%4==0 && step && load(p+8)-load(p+4)==step &&
       load(p+12)-load(p+8)==step && load(p+n-4)==load(p)+step*U(n/4-1)){
        r.kind=Linear;r.param=step;r.weight=U(n);return r;
    }
    // A repeat of arbitrary length can start at any byte. Try a cheap
    // bounded prefix search, independent of byte frequency and zero density.
    auto cap=std::min<size_t>(65536,n/2);
    unsigned attempts=0;
    auto check=[&](size_t i){
        if(key(p+i)!=key(p) || key(p+i+8)!=key(p+8))return false;
        if(++attempts>12)return true;
        unsigned agree=0;
        for(size_t t=0;t<7;++t){
            auto j=i+16+(n-i-24)*t/6;
            agree+=key(p+j)==key(p+j-i);
        }
        if(agree<6)return false;
        r.kind=Cycle;r.param=U(i);return true;
    };
    size_t i=1;
#if defined(__AVX2__) || defined(_M_AVX2)
    auto a=_mm256_set1_epi8(char(p[0])),b=_mm256_set1_epi8(char(p[7]));
    for(;i+31<=cap;i+=32){
        auto matches=_mm256_and_si256(
            _mm256_cmpeq_epi8(a,_mm256_loadu_si256((const __m256i*)(p+i))),
            _mm256_cmpeq_epi8(b,_mm256_loadu_si256((const __m256i*)(p+i+7))));
        U mask=U(_mm256_movemask_epi8(matches));
        while(mask){
            if(check(i+std::countr_zero(mask)))return r;
            mask&=mask-1;
        }
    }
#endif
    for(;i<=cap;++i)if(check(i))return r;
    return r;
}
inline bool confirm(View x,const Plan& p){
    if(p.kind==Cycle)
        return std::memcmp(x.data(),x.data()+p.param,x.size()-p.param)==0;
    if(p.kind==Linear){
        U value=load(x.data()),diff=0;
        for(size_t i=0;i<x.size();i+=4,value+=p.param)diff|=value^load(x.data()+i);
        return !diff;
    }
    return false;
}
struct Edit{uint16_t first,from,count;};
struct PagePlan{
    std::array<Edit,frame/page> edits;
    size_t used=0,removed=0;
    bool plan(View x){
        used=removed=0;
        std::array<uint16_t,2048> slot{};
        const auto pages=x.size()/page;
        for(size_t i=0;i<pages;++i){
            auto p=x.data()+i*page;
            auto h=(key(p+192)^std::rotl(key(p+page-128),23))*0x9e3779b185ebca87ULL;
            auto& s=slot[h>>53];
            auto from=size_t(s);
            s=uint16_t(i+1);
            if(!from)continue;
            --from;
            auto q=x.data()+from*page;
            if(key(q+2048)!=key(p+2048) || std::memcmp(p,q,page))continue;
            if(used && edits[used-1].first+edits[used-1].count==i &&
               edits[used-1].from+edits[used-1].count==from)++edits[used-1].count;
            else edits[used++]={uint16_t(i),uint16_t(from),1};
            removed+=page;
        }
        return removed>=std::max<size_t>(page,x.size()/16);
    }
};
}
