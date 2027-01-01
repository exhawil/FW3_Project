#include "cmd-weave.hpp"
#ifdef CMD_WINDOW
#include "cmd-window.hpp"
static streamlab::Windows windows;
#endif
using namespace streamlab;
static B buf[maxWire],ref[maxWire];
static Entry work[maxCmd];
struct Triple{U l,m,d;};
static Triple result[maxCmd];
static Codec<29,8,4,true> control;
struct Meter{size_t bytes=0;double encode=0,decode=0;};
template<U lanes,bool side,U policy>void run(const Part& p,Meter& cost){
#ifdef CMD_WINDOW
    static Weave<lanes,false,side> codec;
#else
    static Weave<lanes,side> codec;
#endif
    auto v=p.cmd.data();U n=U(p.cmd.size());
    auto start=Clock::now();
    U z=codec.write(buf,work,v,n);
    auto mid=Clock::now();
    auto send=[](U i,U l,U m,U d){result[i]={l,m,d};};
#ifdef CMD_WINDOW
    U m;
    if constexpr(policy==4)m=codec.template read<0>(buf,z,send);
    else{
        m=windows.read<lanes,side,policy>(buf,z,send);
        if constexpr(policy&2)if(m<=maxCmd)resolveRanks(result,m);
    }
#else
    U m=codec.template read<policy>(buf,z,send);
#endif
    auto end=Clock::now();
    check(z<=maxWire && n==m);
    for(U j=0;j<n;++j)check(v[j].literal==result[j].l && v[j].match==result[j].m && v[j].distance==result[j].d);
    cost.bytes+=z;
    cost.encode+=std::chrono::duration<double,std::micro>(mid-start).count();
    cost.decode+=std::chrono::duration<double,std::micro>(end-mid).count();
    if constexpr(lanes==1 && !side && !policy){
        auto bytes=control.encode(ref,work,v,n);check(z==bytes);
        if(n)check(!memcmp(buf+8,ref+8,z-8) && buf[2]==ref[2] && buf[3]==ref[4] && buf[4]==ref[6]);
    }
}
int wmain(int argc,wchar_t** argv)try{
    check(argc==3);
    puts("set,frame,mode,parts,count,seq,bytes,encode,decode");
    each(argc,argv,[](U s,U id,size_t,size_t,auto& all){
        constexpr auto functions=std::array{
#ifdef CMD_WINDOW
            run<1,false,4>,run<1,false,0>,run<1,false,1>,run<1,false,2>,
            run<2,false,0>,run<2,false,2>,run<2,true,0>,run<2,true,1>,run<2,true,2>,
            run<3,true,0>,run<4,true,0>,run<4,true,2>
#else
            run<1,false,0>,run<1,false,1>,run<2,false,0>,run<2,false,1>,
            run<3,false,1>,run<4,false,1>,run<1,true,1>,run<2,true,1>,run<3,true,1>,run<4,true,1>
#endif
        };
        Meter cost[functions.size()]{};
        U k=id;size_t seq=0,n=0;
        for(auto& p:all){
            for(U j=0;j<functions.size();++j){
                U mode=(j+k)%functions.size();functions[mode](p,cost[mode]);
            }
            ++k;seq+=p.src.size();n+=p.cmd.size();
        }
        for(U j=0;j<functions.size();++j){
            auto a=cost[j];
            printf("%u,%u,%u,%zu,%zu,%zu,%zu,%.3f,%.3f\n",s,id,j,all.size(),n,seq,a.bytes,a.encode,a.decode);
        }
    });
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
