#include "cmd-core.hpp"
using namespace streamlab;
struct Last{U tick,at;};
static Last logbook[4194305];
int wmain(int argc,wchar_t** argv)try{
    puts("set,frame,count,rep,explicit,bits,seen,seenbits,age8,age32,age128,age512,age2048,other,nearA,nearB,nearC,nearAny,samepage,aligned,significant");
    U epoch=0;
    each(argc,argv,[&](U s,U i,size_t,size_t,auto& parts){
        W cnt=0,reps=0,cost=0,seen=0,previous=0,age[6]{},a=0,b=0,c=0,any=0,page=0,aligned=0,large=0;
        for(auto& p:parts){
            ++epoch;History h;U j=0;
            for(auto& x:p.cmd){
                U d=x.distance,r=h.rank(d);check(d && d<=4194304);++cnt;
                auto& slot=logbook[d];
                if(r<=3)++reps;
                else{
                    U bits=std::bit_width(r)-1;cost+=bits;
                    if(slot.tick==epoch){
                        U z=j-slot.at;
                        ++seen;previous+=bits;
                        ++age[(z>8)+(z>32)+(z>128)+(z>512)+(z>2048)];
                    }
                    if(d>=256){
                        ++large;
                        bool u=d-h.a+16<32,v=d-h.b+16<32,w=d-h.c+16<32;
                        a+=u;b+=v;c+=w;any+=u||v||w;
                        page+=(d>>8)==(h.a>>8);aligned+=!(d&15);
                    }
                }
                slot={epoch,j++};
                if(r>2)h.c=h.b;
                if(r>1)h.b=h.a;
                h.a=d;
            }
        }
        printf("%u,%u",s,i);
        for(auto x:{cnt,reps,cnt-reps,cost,seen,previous,age[0],age[1],age[2],age[3],age[4],age[5],a,b,c,any,page,aligned,large})
            printf(",%llu",x);
        puts("");
    });
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
