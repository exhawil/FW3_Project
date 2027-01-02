#pragma once
#include "route-signals.hpp"
#include "sparse.hpp"
namespace ast3::classifier {
using Input=View;
#include "classifier.hpp"
}
namespace ast3 {
inline bool textMix(View x){
    if(x.size()<131072)return false;
    U ascii=0,controls=0;
    for(U i=0;i<32;++i){
        auto p=x.data()+i*(x.size()-128)/31;
        for(U k=0;k<128;k+=32){
            auto a=_mm256_loadu_si256((const __m256i*)(p+k));
            auto lt=[&](int v){return _mm256_cmpgt_epi8(_mm256_set1_epi8(char(v)),a);};
            auto eq=[&](int v){return _mm256_cmpeq_epi8(_mm256_set1_epi8(char(v)),a);};
            auto low=lt(32);
            auto allow=_mm256_or_si256(_mm256_or_si256(eq(9),eq(10)),eq(13));
            auto bad=_mm256_and_si256(low,_mm256_cmpgt_epi8(a,_mm256_setzero_si256()));
            controls+=std::popcount(U(_mm256_movemask_epi8(_mm256_andnot_si256(allow,bad))));
            ascii+=std::popcount(U(_mm256_movemask_epi8(_mm256_andnot_si256(low,lt(127)))));
        }
        if(controls>32)return false;
    }
    return ascii>=2048;
}
inline bool hasPairs(View x){
    // Same last-slot replacement and exact matches as echoes(). No loads
    // beyond the sampled windows. A hit never substitutes any input bytes.
    U slots[2048]{},count=0;
    for(U i=0;i<32;++i){
        auto p=x.data()+i*(x.size()-128)/31;
        for(U j=0;j<=112;j+=4){
            U v=load(p+j);
            if(!v || v==load(p+j+4))continue;
            auto& cell=slots[(v*2654435761u)>>21];
            if(cell && key(x.data()+(cell-1))==key(p+j) && ++count==32)return true;
            cell=U(p+j-x.data())+1;
        }
    }
    return false;
}
inline U chooseProfile(View x,U arm){
    if(!arm || x.size()<131072)return 0;
    if(arm<3)return textMix(x) && (arm==1 || echoes(x).pairs>=32)?77:0;
    U mode=classifier::selectProfile(x);
    if(arm==4 && mode==74 && textMix(x) && hasPairs(x))return 77;
    return mode;
}
struct RouteApi {
    bool predict=false;
    bool word=false;
    bool fringe=false;
    bool history=false;
    bool strata=true;
    Api active;
    using Mutable=size_t(*)(char*,B*,size_t,B*,size_t);
    Mutable owned=nullptr;
    void (*select)(U);
    bool parallel;
    RouteApi(const wchar_t* file,bool pack,bool multi):active(file),
        select(file && pack?(void(*)(U))GetProcAddress(active.mod,"AstRoute"):nullptr),parallel(multi){
        if(!file)return;
        if(!pack && multi){
            active.unpack=(Api::Fn)GetProcAddress(active.mod,"AstUnpackParallel");
            need(active.unpack);
        }
        if(pack)owned=(Mutable)GetProcAddress(active.mod,"AstPackOwned");
        need(!pack || (select && owned));
    }
};
struct RouteBase {
    RouteApi& api;
    DuoBase active;
    std::vector<U> slots;
    explicit RouteBase(RouteApi& a):api(a),active(a.active){}
    void unpack(View x,Out y){need(!api.select);active.unpack(x,y);}
    size_t pack(View x,Out y,Out writable={},bool defer=false,Out predicted={},const B** landed=nullptr){
        need(api.select);
        U profile=chooseProfile(x,4);
        if(profile==42)return sparse::encode<30|128>(x,y,slots,api.parallel,defer,predicted,landed);
        api.select(profile);
        if(profile==74 && !writable.empty()){
            need(x.data()==writable.data() && x.size()==writable.size());
            auto n=api.owned(active.ctx,writable.data(),x.size(),y.data(),y.size());
            need(n>10 && n<=y.size());
            return n;
        }
        return active.pack(x,y);
    }
};
}
