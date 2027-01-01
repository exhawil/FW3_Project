#pragma once
#include "route-signals.hpp"
#ifdef SPARSE_TRIAL
#include "sparse.hpp"
#endif
namespace ast3::classifier {
using Input=View;
#include "../ast-research/profile.hpp"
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
#ifdef ROUTE_FILE
    Api active;
    using Mutable=size_t(*)(char*,B*,size_t,B*,size_t);
    Mutable owned=nullptr;
#else
    Api trial,installed;
#endif
    void (*select)(U);
    U arm=0;
    bool parallel=false;
    static fs::path trialPath(){
        wchar_t path[32768];
        auto n=GetModuleFileNameW(nullptr,path,32768);
        need(n && n<32768);
        return fs::path(path).parent_path()/L"route.dll";
    }
#ifdef ROUTE_FILE
    RouteApi(const wchar_t* file,bool pack):active(pack?trialPath().c_str():file),
        select(pack?(void(*)(U))GetProcAddress(active.mod,"AstRoute"):nullptr){
        need(!pack || select);
        if(pack)owned=(Mutable)GetProcAddress(active.mod,"AstPackOwned");
        need(!pack || owned);
    }
#else
    explicit RouteApi(const wchar_t* file):trial(trialPath().c_str()),installed(file),
        select((void(*)(U))GetProcAddress(trial.mod,"AstRoute")){need(select);}
#endif
};
struct RouteBase {
    RouteApi& api;
#ifdef ROUTE_FILE
    DuoBase active;
    explicit RouteBase(RouteApi& a):api(a),active(a.active){}
    void unpack(View x,Out y){need(!api.select);active.unpack(x,y);}
#else
    DuoBase encoder,decoder;
    explicit RouteBase(RouteApi& a):api(a),encoder(a.trial),decoder(a.installed){}
    void unpack(View x,Out y){decoder.unpack(x,y);}
#endif
#ifdef SPARSE_TRIAL
    std::vector<U> slots;
#endif
    size_t pack(View x,Out y,Out writable={}){
        need(api.select);
        U profile=chooseProfile(x,std::min(api.arm,4u));
#ifdef SPARSE_TRIAL
        if(profile==42 && api.arm>=5){
            if(api.arm==5)return sparse::encode<14|128>(x,y,slots,api.parallel);
            return sparse::encode<30|128>(x,y,slots,api.parallel);
        }
#endif
        api.select(profile);
#ifdef ROUTE_FILE
        if(profile==74 && !writable.empty()){
            need(x.data()==writable.data() && x.size()==writable.size());
            auto n=api.owned(active.ctx,writable.data(),x.size(),y.data(),y.size());
            need(n>10 && n<=y.size());
            return n;
        }
        return active.pack(x,y);
#else
        return encoder.pack(x,y);
#endif
    }
};
}
