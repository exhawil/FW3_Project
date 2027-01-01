#define NOMINMAX
#include <windows.h>
#undef small
#undef far
#include <string>
#include <vector>
#include <cstdio>
#include <random>
#include <algorithm>
#include <stdexcept>
#include <source_location>
extern "C" {
#include "compress/zstd_double_fast.h"
}
#include "orbit.hpp"
unsigned orbitMode=164;
void test(bool condition,const std::source_location& location=std::source_location::current()){
    if(!condition)throw std::runtime_error(std::to_string(location.line()));
}
struct Space{
    BYTE* data;
    Space(){
        data=(BYTE*)VirtualAlloc(nullptr,270336,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE);
        DWORD old;
        test(data && VirtualProtect(data,4096,PAGE_NOACCESS,&old) && VirtualProtect(data+266240,4096,PAGE_NOACCESS,&old));
    }
    ~Space(){VirtualFree(data,0,MEM_RELEASE);}
};
#ifdef SHORT_VECTOR
void checkVectors(BYTE* end){
    auto check=[&](unsigned n,unsigned d){
        BYTE* p=end-n;
        BYTE* q=p-d;
        std::memset(q,0x53,n+d);
        for(unsigned j=0;j<=n;++j){
            if(n>260 && j>=128 && n-j>128 && j%4096>1)continue;
            if(j<n)p[j]^=0xc3;
#define CHECK_WIDTH(k) test(orbit::measureRun<k>(p,q,end)==j)
            CHECK_WIDTH(13);CHECK_WIDTH(14);CHECK_WIDTH(15);CHECK_WIDTH(16);
            CHECK_WIDTH(17);CHECK_WIDTH(18);CHECK_WIDTH(19);CHECK_WIDTH(20);
#undef CHECK_WIDTH
            if(j<n)p[j]^=0xc3;
        }
    };
    for(unsigned d:{1u,3u,31u,32u,63u,64u,127u,4097u,131072u}){
        for(unsigned n=0;n<=260;++n)check(n,d);
        for(unsigned n:{4095u,4096u,4097u,131071u,131072u})check(n,d);
    }
}
#endif
#ifdef GAP_FINAL
// Exercise the two selected SIMD marker forms against scalar scoring
// with the first unreadable byte immediately after the block.
static void checkMarkers(BYTE* end){
    std::mt19937 rng(1406);
    for(unsigned trial=0;trial<64;++trial){
        for(unsigned i=1;i<=192;++i)end[-int(i)]=trial<4?BYTE(trial*85):BYTE(rng());
        for(unsigned n=1;n<=128;++n)for(unsigned phase=0;phase<32;++phase){
            auto p=end-n,anchor=p-phase;
            const unsigned advance=32-phase;
            size_t first=std::min(n,16u),best=std::min(n,32u);
            if(n>=25){
                for(unsigned j=1;j<=16;++j){
                    if(((p[j]^(p[j+1]*2))&15)==0){first=j;break;}
                }
            }
            if(n>=advance+40){
                unsigned least=256;
                for(unsigned j=advance;j<advance+32;++j){
                    unsigned score=BYTE(p[j]^(p[j+1]*2)^0x57);
                    if(score<least){least=score;best=j;}
                }
            }
            test(first==orbit::markerStep<2>(p,anchor,end));
            test(best==orbit::markerStep<23>(p,anchor,end));
        }
    }
}
#endif
int main(int argc,char** argv)try{
    if(argc==2)orbitMode=std::stoul(argv[1]);
#ifdef GAP_TEST
#ifdef GAP_FINAL
    test(orbitMode==16427 || orbitMode==16482 || orbitMode==16503);
#elif defined(GAP_MARK)
    test(orbitMode>=16480 && orbitMode<=16511);
#else
    test(orbitMode>=16416 && orbitMode<=16447);
#endif
#else
    test(orbitMode==164 || orbitMode==180 || orbitMode==181 ||
         (orbitMode>=545 && orbitMode<=557) || (orbitMode>=561 && orbitMode<=575) ||
         (orbitMode>=1570 && orbitMode<=1575) || orbitMode==2618 ||
         (orbitMode>=4128 && orbitMode<=4156) || (orbitMode>=8224 && orbitMode<=8235));
#endif
    Space region;
#ifdef GAP_FINAL
    checkMarkers(region.data+266240);
#endif
#ifdef SHORT_VECTOR
    checkVectors(region.data+266240);
#else
    test(orbitMode<4141 || orbitMode>4148);
#endif
    std::mt19937 rng(1336);
    std::vector<BYTE> lit(131072+WILDCOPY_OVERLENGTH);
    std::vector<SeqDef> seq(32768);
    std::vector<U32> wide(1<<17),slim(1<<13);
#ifdef LEAD_GUARD
    auto checkWide=wide,checkSlim=slim;
    auto checkLit=lit;
    auto checkSeq=seq;
#endif
    puts("bits,case,raw,history,seq,matched,tail");
    for(unsigned bits:{15u,17u}){
        for(unsigned t=0;t<3000;++t){
            const unsigned sizes[]={16,17,18,19,31,32,33,63,64,65,4095,4096,8191,8192,65535,65536,65537,131064,131071,131072};
            const auto n=t<256?16+t:t<1600?sizes[(t/8)%std::size(sizes)]:16+rng()%131057;
            const auto history=t%3==0?0:t%3==1?128:rng()%131073;
            const auto limit=n+history;
            BYTE* base=t%4==1?region.data+4096:region.data+266240-limit;
            const auto delta=1+rng()%513;
            for(unsigned i=0;i<limit;++i){
                const auto v=rng();
                if(t%8==0)base[i]=0;
                else if(t%8==1)base[i]=BYTE(v&7);
                else if(t%8==2)base[i]=BYTE(i);
                else if(t%8<7 && i>=delta && i%512<120*(t%8-2))base[i]=base[i-delta];
                else base[i]=BYTE(v);
            }
            ZSTD_MatchState_t ms{};
            ms.window.base=base;ms.window.nextSrc=base+limit;
            ms.window.dictLimit=history?rng()%(history+1):0;
            auto& cp=ms.cParams;
            cp.minMatch=bits==15?6:5;cp.hashLog=bits;cp.chainLog=13;
            cp.windowLog=17+t%3;cp.strategy=ZSTD_dfast;
            const auto low=ZSTD_getLowestPrefixIndex(&ms,limit,cp.windowLog);
            std::fill_n(wide.begin(),1u<<bits,t%4?0u:0xffffffffu);
            std::fill(slim.begin(),slim.end(),t%4?0u:0xffffffffu);
            ms.hashTable=wide.data();ms.chainTable=slim.data();
            for(unsigned i=0;i<history;i+=7){
                auto word=MEM_readLE64(base+i);
                wide[ZSTD_hash8(word,bits,0)]=i;
                slim[bits==15?ZSTD_hash6(word,13,0):ZSTD_hash5(word,13,0)]=i;
            }
            auto src=base+history;
            SeqStore_t out{};
            out.litStart=out.lit=lit.data();out.maxNbLit=131072;
            out.sequencesStart=out.sequences=seq.data();out.maxNbSeq=seq.size();
            U32 offsets[3]={t%4==1?1u:delta,t%5==0?4u:1u+rng()%131072,8};
            U32 decoder[3]={offsets[0],offsets[1],offsets[2]};
            test(orbit::eligible(&ms,src,n));
#ifdef LEAD_GUARD
            auto refms=ms;
            checkWide=wide;checkSlim=slim;
            refms.hashTable=checkWide.data();refms.chainTable=checkSlim.data();
            auto ref=out;
            ref.litStart=ref.lit=checkLit.data();
            ref.sequencesStart=ref.sequences=checkSeq.data();
            U32 checkOff[3]={offsets[0],offsets[1],offsets[2]};
            auto trial=orbitMode;
            orbitMode=164;
            auto refTail=orbit::run(&refms,&ref,checkOff,src,n);
            orbitMode=trial;
#endif
            auto tail=orbit::run(&ms,&out,offsets,src,n);
#ifdef LEAD_GUARD
            test(refTail==tail && wide==checkWide && slim==checkSlim);
            test(!std::memcmp(checkOff,offsets,sizeof offsets));
            test(ref.longLengthType==out.longLengthType && ref.longLengthPos==out.longLengthPos);
            test(ref.lit-ref.litStart==out.lit-out.litStart);
            test(ref.sequences-ref.sequencesStart==out.sequences-out.sequencesStart);
            test(!std::memcmp(ref.litStart,out.litStart,size_t(out.lit-out.litStart)));
            test(!std::memcmp(ref.sequencesStart,out.sequencesStart,size_t(out.sequences-out.sequencesStart)*sizeof(SeqDef)));
#endif
            size_t pos=history,literals=0,matched=0;
            for(auto it=out.sequencesStart;it<out.sequences;++it){
                auto r=ZSTD_getSequenceLength(&out,it);
                test(r.matchLength>=4 && r.litLength+r.matchLength<=limit-pos);
                test(std::memcmp(base+pos,lit.data()+literals,r.litLength)==0);
                pos+=r.litLength;literals+=r.litLength;
                ZSTD_updateRep(decoder,it->offBase,!r.litLength);
                test(decoder[0] && decoder[0]<=pos-low);
                test(std::memcmp(base+pos,base+pos-decoder[0],r.matchLength)==0);
                pos+=r.matchLength;matched+=r.matchLength;
            }
            test(offsets[0]==decoder[0] && offsets[1]==decoder[1]);
            test(lit.data()+literals==out.lit && pos+tail==limit);
            printf("%u,%u,%u,%u,%zu,%zu,%zu\n",bits,t,unsigned(n),unsigned(history),size_t(out.sequences-out.sequencesStart),matched,tail);
        }
    }
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"orbit guard failure at %s\n",e.what());return 1;}
