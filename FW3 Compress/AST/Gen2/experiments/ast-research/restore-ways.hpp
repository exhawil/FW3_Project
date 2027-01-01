#pragma once
#include "burst-copy.hpp"
template<U mode>__declspec(noinline) static size_t sample(B* p,size_t cap,size_t prior,
                                        const B* lit,size_t len,const Cmd* cmds,U count){
    if constexpr(mode==99)return spanrun::Fast<691>{}.finish(p,cap,prior,lit,len,const_cast<Cmd*>(cmds),count);
    else return burst::Copy<mode>::finish(p,cap,prior,lit,len,cmds,count);
}
#define WAY(i) std::pair{i,&sample<i>}
static constexpr auto ways=std::array{WAY(99),WAY(0),WAY(1),WAY(2),WAY(3),WAY(4),WAY(5),
    WAY(6),WAY(7),WAY(8),WAY(9),WAY(10),WAY(11),WAY(12),WAY(13),WAY(14),WAY(15)};
#undef WAY
static bool sweep(B* dst,size_t cap,size_t prior,const B* lit,size_t len,const Cmd* cmds,U n,size_t pos){
    constexpr U rounds=3;
    W times[ways.size()]{};
    for(U t=0;t<rounds;++t)for(U j=0;j<ways.size();++j){
        U k=(frameId+part+t*5+(t==1?ways.size()-1-j:j))%ways.size();
        std::memset(dst,0x42+k+t,cap);
        auto start=Clock::now();
        auto got=ways[k].second(dst,cap,prior,lit,len,cmds,n);
        auto end=Clock::now();
        times[k]+=std::chrono::duration_cast<std::chrono::nanoseconds>(end-start).count();
        if(got!=pos || std::memcmp(dst,reference,pos))return false;
    }
    for(U j=0;j<ways.size();++j)
        printf("%u,%u,%u,%u,%d,%llu,%u\n",setId,frameId,part,n,ways[j].first,times[j],rounds);
    return true;
}
