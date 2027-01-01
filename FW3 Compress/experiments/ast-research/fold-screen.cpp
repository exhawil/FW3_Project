#include "cmd-pulse.hpp"
using namespace streamlab;
static Weave<2,false> writer;
static Pulse pulse;
static Entry tmp[maxCmd];
static B buf[maxWire];
struct Triple{U l,m,r;};
static_assert(sizeof(Triple)==12);
static Triple out[maxCmd],ref[maxCmd];
struct Record{W bytes=0,enc=0,dec=0;};
template<U cut,U fit,U layout=0>static void run(Record& t,const Cmd* cmd,U n){
    auto a=Clock::now();
    U z=writer.write<0,516,cut,fit,layout>(buf,tmp,cmd,n);
    auto b=Clock::now();
    check(z<=maxWire);
    std::memset(out,0xa5,n*sizeof(Triple));
    auto c=Clock::now();
    U got=pulse.read<3694724,cut,layout>(buf,z,[](U j,U l,U m,U r){out[j]={l,m,r};});
    auto d=Clock::now();
    check(got==n && !std::memcmp(out,ref,n*sizeof(Triple)));
    t.bytes+=z;
    t.enc+=std::chrono::duration_cast<std::chrono::nanoseconds>(b-a).count();
    t.dec+=std::chrono::duration_cast<std::chrono::nanoseconds>(d-c).count();
}
int wmain(int argc,wchar_t** argv)try{
    puts("set,frame,mode,parts,count,bytes,enc,dec");
    each(argc,argv,[](U s,U i,size_t,size_t,const auto& all){
#ifdef TIER_SCREEN
        constexpr auto methods=[]<size_t... I>(std::index_sequence<I...>){
            return std::array{run<3,0,I>...};
        }(std::make_index_sequence<28>{});
#elif defined(FOLD_FIT)
        constexpr auto methods=std::array{run<1,0>,run<1,1>,run<1,2>,run<1,3>,run<1,4>,run<1,5>,run<1,6>,run<3,0>};
#else
        constexpr auto methods=std::array{run<1,0>,run<2,0>,run<3,0>,run<4,0>,run<5,0>};
#endif
        constexpr U count=U(methods.size());
        Record v[count]{};
        U k=i,num=0;
        for(auto& p:all){
            auto cmd=p.cmd.data();U n=U(p.cmd.size());num+=n;
            check(n<=maxCmd);
            History h;
            for(U j=0;j<n;++j){
                U d=cmd[j].distance,r=h.rank(d);
                ref[j]={cmd[j].literal,cmd[j].match,r};
                if(r>2)h.c=h.b;
                if(r>1)h.b=h.a;
                h.a=d;
            }
            for(U j=0;j<count;++j){
                U mode=(k+j)%count;methods[mode](v[mode],cmd,n);
            }
            ++k;
        }
        for(U j=0;j<count;++j)
            printf("%u,%u,%u,%zu,%u,%llu,%llu,%llu\n",s,i,j,all.size(),num,v[j].bytes,v[j].enc,v[j].dec);
    });
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
