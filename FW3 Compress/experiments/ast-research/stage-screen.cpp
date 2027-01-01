#include "cmd-weave.hpp"
using namespace streamlab;
static Weave<2,false> model;
static B reference[maxWire],output[maxWire];
static Entry tmp[maxCmd];
static SeqDef rows[maxCmd];
struct Direct {
    const SeqStore_t* store;
    Cmd lengths(U i)const {
        auto len=ZSTD_getSequenceLength(store,store->sequencesStart+i);
        return {len.litLength,len.matchLength,0};
    }
    Cmd operator[](U i)const {
        Cmd v=lengths(i);
        v.distance=store->sequencesStart[i].offBase-3;
        return v;
    }
};
template<U mode>static U encode(Direct src,U n){
    return model.write<0,mode>(output,tmp,src,n);
}
#ifdef STAGE_GUARD
#include "stage-guard.hpp"
#else
int wmain(int argc,wchar_t** argv)try{
    puts("set,frame,mode,parts,count,bytes,ns");
    each(argc,argv,[](U s,U i,size_t,size_t,const auto& all){
#ifdef STAGE_CURSOR
        constexpr auto methods=std::array{encode<0>,encode<4>,encode<64>,encode<132>,encode<256>,encode<260>,encode<320>,encode<388>,encode<512>,encode<516>,encode<576>,encode<644>,encode<768>,encode<772>,encode<832>,encode<900>};
#elif defined(STAGE_BANKS)
        constexpr auto methods=std::array{encode<0>,encode<16>,encode<32>,encode<48>,encode<64>,encode<80>,encode<96>,encode<112>,
            encode<132>,encode<148>,encode<164>,encode<180>,encode<196>,encode<212>,encode<228>,encode<244>};
#else
        constexpr auto methods=std::array{encode<0>,encode<1>,encode<2>,encode<3>,encode<4>,encode<5>,encode<6>,encode<7>,
            encode<8>,encode<9>,encode<10>,encode<11>,encode<12>,encode<13>,encode<14>,encode<15>};
#endif
        constexpr U count=U(methods.size());
        W times[count]{};
        U offset=i,raw=0,wire=0;
        for(auto& part:all){
            U n=U(part.cmd.size());check(n<=maxCmd);
            U z=model.write(reference,tmp,part.cmd.data(),n);
            check(z<=maxWire);raw+=n;wire+=z;
            SeqStore_t seq{};seq.sequencesStart=rows;seq.sequences=rows+n;
            for(U j=0;j<n;++j){
                const auto& x=part.cmd[j];
                U l=x.literal,m=x.match-3;
                if((l|m)>=65536){
                    check(!seq.longLengthType && std::min(l,m)<65536);
                    seq.longLengthPos=j;
                    seq.longLengthType=l>=65536?ZSTD_llt_literalLength:ZSTD_llt_matchLength;
                }
                rows[j].litLength=uint16_t(l);rows[j].mlBase=uint16_t(m);
                rows[j].offBase=x.distance+3;
            }
            for(U j=0;j<count;++j){
                U mode=(offset+j)%count;
                std::memset(output,0xa5,z);
                auto a=Clock::now();
                U bytes=methods[mode]({&seq},n);
                auto b=Clock::now();
                times[mode]+=std::chrono::duration_cast<std::chrono::nanoseconds>(b-a).count();
                check(bytes==z && !std::memcmp(reference,output,z));
            }
            ++offset;
        }
        for(U j=0;j<count;++j)printf("%u,%u,%u,%zu,%u,%u,%llu\n",s,i,j,all.size(),raw,wire,times[j]);
    });
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
#endif
