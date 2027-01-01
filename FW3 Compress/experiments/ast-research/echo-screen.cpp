#include "cmd-window.hpp"
using namespace streamlab;
static Weave<2,false> writer;
static Windows decoder;
static B buf[maxWire];
static Entry work[maxCmd];
struct Triple{U l,m,r;};
static Triple out[maxCmd];
struct Cost{W bytes=0,hits=0,bitGain=0,enc=0,dec=0,resolve=0;};
template<U id>static void run(const Part& p,Cost& cost){
    U n=U(p.cmd.size());
    auto start=Clock::now();
    U bytes=writer.write<id>(buf,work,p.cmd.data(),n);
    auto mid=Clock::now();
    U got=decoder.read<2,false,2,id>(buf,bytes,[](U j,U l,U m,U r){out[j]={l,m,r};});
    auto stop=Clock::now();
    check(got==n && bytes<=maxWire);
    History h;
    Echo<id> predictor;
    for(U j=0;j<n;++j){
        auto& x=out[j];U r=x.r;
        U d=predictor.decode(h,r,x.l,x.m);
        predictor.advance(d,x.l,x.m);
        if(r>2)h.c=h.b;
        if(r>1)h.b=h.a;
        x.r=h.a=d;
    }
    auto end=Clock::now();
    for(U j=0;j<n;++j){
        auto& v=p.cmd[j];
        check(out[j].l==v.literal && out[j].m==v.match && out[j].r==v.distance);
        if(work[j].d>=23){
            ++cost.hits;
            cost.bitGain+=std::bit_width(v.distance+3)-1-work[j].pad;
        }
    }
    cost.bytes+=bytes;
    auto ns=[](auto t){return std::chrono::duration_cast<std::chrono::nanoseconds>(t).count();};
    cost.enc+=ns(mid-start);cost.dec+=ns(stop-mid);cost.resolve+=ns(end-stop);
}
#define METHOD(x) std::pair{x,&run<x>}
int wmain(int argc,wchar_t** argv)try{
    puts("set,frame,mode,bytes,hits,gross,enc,dec,resolve");
    each(argc,argv,[](U s,U i,size_t,size_t,auto& parts){
#ifdef ECHO_SECOND
        constexpr auto tests=std::array{METHOD(0),METHOD(205),METHOD(405),METHOD(1406),METHOD(1503),METHOD(1504),METHOD(1505),METHOD(1603),METHOD(1604),METHOD(1605),METHOD(1606),METHOD(1703),METHOD(1704),METHOD(1705),METHOD(1706),METHOD(1804),METHOD(1805),METHOD(1905),METHOD(1906),METHOD(2005),METHOD(2006)};
#else
        constexpr auto tests=std::array{METHOD(0),METHOD(105),METHOD(203),METHOD(204),METHOD(205),
            METHOD(206),METHOD(305),METHOD(405),METHOD(406),METHOD(1406),METHOD(1407),
            METHOD(505),METHOD(507),METHOD(509),METHOD(607),METHOD(707),METHOD(709),
            METHOD(805),METHOD(905),METHOD(1005),METHOD(1105),METHOD(1205),METHOD(1305)};
#endif
        Cost costs[tests.size()]{};U k=i;
        for(auto& p:parts){
            for(U j=0;j<tests.size();++j){
                U m=(k+j)%tests.size();tests[m].second(p,costs[m]);
            }
            ++k;
        }
        for(U j=0;j<tests.size();++j){
            auto a=costs[j];
            printf("%u,%u,%u,%llu,%llu,%llu,%llu,%llu,%llu\n",s,i,tests[j].first,a.bytes,a.hits,a.bitGain,a.enc,a.dec,a.resolve);
        }
    });
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
