#include "cmd-state.hpp"
using namespace streamlab;
static B wireBuf[maxWire];
static Cmd recovered[maxCmd];
static Entry tmp[maxCmd];
struct Sum{size_t bytes=0,win=0,savings=0;double encode=0,decode=0;};
#ifdef CMD_COST
static Meter counters[32]{};
#endif
template<U config,U log=9,U layout=0>void run(const Part& part,Sum& s){
    static Codec<config,log,layout> codec;
    auto start=Clock::now();
    U z=codec.encode(wireBuf,tmp,part.cmd.data(),U(part.cmd.size()));
    auto mid=Clock::now();
    U n=codec.decode(recovered,wireBuf,z);
    auto end=Clock::now();
    check(n==part.cmd.size() && z<=maxWire);
    for(U j=0;j<n;++j){
        auto& c=part.cmd[j];auto& x=recovered[j];
        check(x.distance==c.distance && x.match==c.match && x.literal==c.literal);
    }
    s.bytes+=z;
    if(z<part.src.size()){++s.win;s.savings+=part.src.size()-z;}
    s.encode+=std::chrono::duration<double,std::micro>(mid-start).count();
    s.decode+=std::chrono::duration<double,std::micro>(end-mid).count();
}
int wmain(int argc,wchar_t** argv)try{
    puts("set,frame,mode,parts,count,seq,bytes,wins,optimistic,encode,decode"
#ifdef CMD_COST
    ",ideal,scaled,head,tail"
#endif
    );
    each(argc,argv,[](U s,U id,size_t n,size_t bytes,auto& all){
        constexpr auto funcs=std::array{
#ifdef CMD_LAYOUT
            run<29,8>,run<29,8,1>,run<29,8,2>,run<29,8,3>,run<29,8,4>,
            run<29,9>,run<29,9,1>,run<29,9,2>,run<29,9,3>,run<29,9,4>
#elif defined(CMD_COST)
            run<0>,run<3>,run<13>,run<16>,run<19>,run<29>,run<29,8>,run<29,10>
#else
            run<0>,run<1>,run<2>,run<3>,run<4>,run<5>,run<12>,run<13>,run<3,8>,run<3,10>
#endif
        };
        Sum sums[funcs.size()]{};
#ifdef CMD_COST
        std::fill_n(counters,funcs.size(),Meter{});
#endif
        size_t pos=id,total=0,count=0;
        for(auto& p:all){
            total+=p.src.size();count+=p.cmd.size();
            for(size_t j=0;j<funcs.size();++j){
                size_t m=(pos+j)%funcs.size();
#ifdef CMD_COST
                meter=counters[m];
#endif
                funcs[m](p,sums[m]);
#ifdef CMD_COST
                counters[m]=meter;
#endif
            }
            ++pos;
        }
        for(U j=0;j<funcs.size();++j){
            auto x=sums[j];
            printf("%u,%u,%u,%zu,%zu,%zu,%zu,%zu,%zu,%.3f,%.3f",s,id,j,all.size(),count,total,x.bytes,x.win,x.savings,x.encode,x.decode);
#ifdef CMD_COST
            auto a=counters[j];
            printf(",%.3f,%.3f,%zu,%zu",a.ideal,a.scaled,a.head,a.tail);
#endif
            puts("");
        }
    });
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
