#include "cmd-parts.hpp"
using namespace streamlab;
struct Shape{
    U hits=0,flips=0,runs=0;
    bool previous=false;
    void add(bool yes,bool first){
        hits+=yes;
        flips+=!first && previous!=yes;
        runs+=!yes && (first || previous);
        previous=yes;
    }
};
int wmain(int argc,wchar_t** argv)try{
    puts("set,frame,mode,parts,count,hit,flips,missruns");
    each(argc,argv,[](U s,U i,size_t,size_t,const auto& all){
        if(s>2)return;
        Shape stats[6]{};
        U total=0;
        for(auto& p:all){
            bool first=true;
            for(auto& c:p.cmd){
                U gap=c.literal,base=c.match-3;
                bool tests[]={(gap|base)<256,gap<12&&base<22,
                    gap<16&&base<32,gap<16&&base<64,
                    gap<32&&base<64,gap<32&&base<128};
                for(U m=0;m<6;++m)stats[m].add(tests[m],first);
                first=false;
                ++total;
            }
        }
        for(U m=0;m<6;++m)printf("%u,%u,%u,%zu,%u,%u,%u,%u\n",
            s,i,m+1,all.size(),total,stats[m].hits,stats[m].flips,stats[m].runs);
    });
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
