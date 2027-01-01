#pragma once
#include "plan.hpp"
namespace ast3 {
struct Echo {
    U words=0,pairs=0,chains=0,ascii=0,low=0,zeros=0,run=0;
};
inline Echo echoes(View x){
    need(x.size()>=128 && x.size()<=frame);
    U slots[2048]{};
    Echo e;
    for(U i=0;i<32;++i){
        auto p=x.data()+i*(x.size()-128)/31;
        for(U j=0;j<128;++j){
            e.ascii+=U(p[j]-32)<95;
            e.low+=(p[j]<32 && p[j]!=9 && p[j]!=10 && p[j]!=13);
            e.zeros+=p[j]==0;
        }
        for(U j=0;j<=112;j+=4){
            const auto v=load(p+j);
            if(!v || v==load(p+j+4)){++e.run;continue;}
            auto& cell=slots[(v*2654435761u)>>21];
            if(cell){
                auto q=x.data()+cell-1;
                e.words+=load(q)==v;
                e.pairs+=key(q)==key(p+j);
                e.chains+=key(q)==key(p+j) && key(q+8)==key(p+j+8);
            }
            cell=U(p+j-x.data())+1;
        }
    }
    return e;
}
}
