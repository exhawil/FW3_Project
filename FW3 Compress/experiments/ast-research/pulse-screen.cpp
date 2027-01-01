#include "cmd-pulse.hpp"
using namespace streamlab;
static Weave<2,false> writer;
static Windows original;
static Pulse pulse;
static B buf[maxWire];
static Entry temp[maxCmd];
struct Triple{U literal,match,rank;};
static_assert(sizeof(Triple)==12);
static Triple result[maxCmd],gold[maxCmd];
template<int opt>static U decode(U bytes){
    auto save=[](U j,U l,U m,U r){result[j]={l,m,r};};
    if constexpr(opt<0)return original.read<2,false,2>(buf,bytes,save);
    else return pulse.read<opt>(buf,bytes,save);
}
int wmain(int argc,wchar_t** argv)try{
    puts("set,frame,mode,parts,count,bytes,ns");
    each(argc,argv,[](U s,U i,size_t,size_t,const auto& all){
#ifdef PULSE_DESC
        constexpr auto methods=std::array{decode<-1>,decode<24704>,decode<286848>,decode<155780>,decode<1597572>,decode<2384000>,decode<2252932>,decode<3694724>,decode<6578304>,decode<6447236>,decode<7889028>,decode<10772608>,decode<10641540>,decode<12083332>,decode<14966912>,decode<14835844>,decode<16277636>};
#elif defined(PULSE_LOW)
        constexpr auto methods=std::array{decode<-1>,decode<24704>,decode<24578>,decode<155776>,decode<155780>,decode<286848>,decode<286852>,decode<548992>,decode<548996>,decode<1204352>,decode<1204356>,decode<1335424>,decode<1335428>,decode<1597568>,decode<1597572>,decode<155856>,decode<549072>};
#elif defined(PULSE_FOURTH)
        constexpr auto methods=std::array{decode<-1>,decode<2>,decode<34>,decode<128>,decode<160>,
            decode<8192>,decode<8194>,decode<8320>,decode<24576>,decode<24578>,decode<24704>,
            decode<73728>,decode<73730>,decode<73856>,decode<90112>,decode<90114>,decode<90240>};
#elif defined(PULSE_THIRD)
        constexpr auto methods=std::array{decode<-1>,decode<2>,decode<256>,decode<258>,decode<384>,
            decode<768>,decode<770>,decode<896>,decode<802>,decode<928>,decode<4096>,decode<4098>,
            decode<4224>,decode<4354>,decode<4864>,decode<4866>,decode<4992>};
#elif defined(PULSE_SECOND)
        constexpr auto methods=std::array{decode<-1>,decode<2>,decode<34>,decode<128>,decode<160>,
            decode<16>,decode<18>,decode<144>,decode<48>,decode<50>,decode<176>,
            decode<80>,decode<82>,decode<208>,decode<112>,decode<114>,decode<240>};
#else
        constexpr auto methods=std::array{decode<-1>,decode<0>,decode<1>,decode<2>,decode<3>,
            decode<4>,decode<5>,decode<6>,decode<7>,decode<8>,decode<9>,decode<10>,
            decode<11>,decode<12>,decode<13>,decode<14>,decode<15>};
#endif
        constexpr U count=U(methods.size());
        W times[count]{};
        U k=i,raw=0,wire=0;
        for(auto& p:all){
            auto v=p.cmd.data();U n=U(p.cmd.size());
            U bytes=writer.write(buf,temp,v,n);
            check(bytes<=maxWire);raw+=n;wire+=bytes;
            History h;
            for(U j=0;j<n;++j){
                U d=v[j].distance,r=h.rank(d);
                gold[j]={v[j].literal,v[j].match,r};
                if(r>2)h.c=h.b;
                if(r>1)h.b=h.a;
                h.a=d;
            }
            for(U j=0;j<count;++j){
                U mode=(k+j)%count;
                std::memset(result,0xa5,n*sizeof(Triple));
                auto start=Clock::now();
                U got=methods[mode](bytes);
                auto stop=Clock::now();
                times[mode]+=std::chrono::duration_cast<std::chrono::nanoseconds>(stop-start).count();
                check(got==n && !std::memcmp(gold,result,n*sizeof(Triple)));
            }
            ++k;
        }
        for(U j=0;j<count;++j)printf("%u,%u,%u,%zu,%u,%u,%llu\n",s,i,j,all.size(),raw,wire,times[j]);
    });
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
