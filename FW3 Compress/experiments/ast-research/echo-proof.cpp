#define CMD_NATIVE
#include "cmd-window.hpp"
#include "run-copy.hpp"
using namespace streamlab;
static void check(bool ok){if(!ok)throw std::runtime_error("distance proof");}
int wmain()try{
    using P=Echo<1605>;
    puts("case,distances,recent,normal,nearA,nearB,nearC");
    U ix=0;
    for(History h:std::array{History{},History{255,256,257},History{4194304,4194280,4194200},
            History{17001,1048351,1000001},History{318,310,300},History{1048576,1048577,1048578}}){
        U n[5]{};
        for(U d=1;d<=4194304;++d){
            P codec;
            U r=codec.encode(h,h.rank(d),d,2,5),sym=std::bit_width(r)-1;
            check(sym<P::symbols && r-(1u<<sym)<(1u<<P::bits(sym)));
            U category=r<=3?0:r<P::flag?1:sym-21;
            ++n[category];
            auto closeTo=[&](int base){int diff=int(d)-base;return diff>=-16 && diff<=15;};
            U expected=(d==h.a || d==h.b || d==h.c)?0:d<256?1:closeTo(h.b)?3:closeTo(h.c)?4:closeTo(h.a)?2:1;
            check(category==expected && codec.decode(h,r,2,5)==d);
        }
        printf("%u,4194304,%u,%u,%u,%u,%u\n",ix++,n[0],n[1],n[2],n[3],n[4]);
    }
    // Hand-crafted bad tokens. No readable prefix in this invocation.
    B dst[128]{},lit[16]{};
    for(U sym=23;sym<=25;++sym){
        for(U j=0;j<32;++j){
            Cmd x{0,3,(1u<<sym)+j};
            check(runner::linear<22>(dst,sizeof dst,0,lit,sizeof lit,&x,1)==runner::bad);
        }
    }
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
