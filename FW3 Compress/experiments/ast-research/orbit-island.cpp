#define NOMINMAX
#include <vector>
#include <string>
#include <random>
#include <cstdio>
#include <stdexcept>
#include <source_location>
extern "C" {
#include "compress/zstd_double_fast.h"
}
#include "orbit.hpp"
unsigned orbitMode=570,gapVisits=0;
static void check(bool ok,std::source_location loc=std::source_location::current()){
    if(!ok)throw std::runtime_error(std::to_string(loc.line()));
}
int main(int argc,char** argv)try{
    check(argc==2);
    std::mt19937 rng(std::stoul(argv[1]));
    constexpr U32 n=131072;
    std::vector<BYTE> block(n),lit(n+WILDCOPY_OVERLENGTH);
    std::vector<SeqDef> seq(n/4);
    std::vector<U32> wide(1<<17),slim(1<<13);
    puts("family,trial,mode,start,length,period,visits,seq,matched,inside,first");
    for(U32 family=0;family<6;++family)for(U32 trial=0;trial<96;++trial){
        const U32 start=32768+rng()%64512;
        const U32 length=family?U32(4096u<<(trial%4)):0;
        const U32 period=family==5?32+rng()%481:8+rng()%121;
        for(auto& x:block)x=BYTE(rng());
        for(U32 j=period;j<length;++j){
            const U32 i=start+j;
            // Short records, with a variable part followed by a shared
            // byte run. Some streams contain no low-entropy byte hint.
            if(family==1 || (family==2 && j%period>=period/3) ||
               (family==3 && j%period>=period/2)){
                block[i]=block[i-period];
                if(family==3 && j%period>=period-3)block[i]=0;
            }else if(family==4 && j%512>=256)block[i]=block[i-256];
            else if(family==5 && (j/period)%2)block[i]=block[i-period];
        }
        for(unsigned m=0;m<=32;++m){
#ifdef GAP_FINAL
            constexpr unsigned chosen[]={570,16427,16482,16503};
            if(m>=std::size(chosen))break;
            orbitMode=chosen[m];
#else
            orbitMode=m==0?570:16415+m;
#ifdef GAP_MARK
            if(m)orbitMode+=64;
#endif
#endif
            std::fill(wide.begin(),wide.end(),0);
            std::fill(slim.begin(),slim.end(),0);
            ZSTD_MatchState_t ms{};
            ms.window.base=block.data();ms.window.nextSrc=block.data()+n;
            ms.hashTable=wide.data();ms.chainTable=slim.data();
            auto& p=ms.cParams;p.hashLog=17;p.chainLog=13;p.windowLog=19;
            p.minMatch=5;p.strategy=ZSTD_dfast;
            SeqStore_t out{};
            out.litStart=out.lit=lit.data();out.maxNbLit=n;
            out.sequencesStart=out.sequences=seq.data();out.maxNbSeq=seq.size();
            U32 offsets[]={1,4,8},rep[]={1,4,8};
            gapVisits=0;
            check(orbit::eligible(&ms,block.data(),n));
            auto tail=orbit::run(&ms,&out,offsets,block.data(),n);
            U32 raw=0,matched=0,inside=0,first=length,literal=0;
            for(auto it=seq.data();it!=out.sequences;++it){
                auto l=ZSTD_getSequenceLength(&out,it);
                check(l.matchLength>=4 && raw+l.litLength+l.matchLength<=n);
                check(!std::memcmp(lit.data()+literal,block.data()+raw,l.litLength));
                raw+=l.litLength;literal+=l.litLength;
                ZSTD_updateRep(rep,it->offBase,!l.litLength);
                check(rep[0] && rep[0]<=raw);
                check(!std::memcmp(block.data()+raw,block.data()+raw-rep[0],l.matchLength));
                auto x=std::max(raw,start),y=std::min(raw+l.matchLength,start+length);
                if(x<y){inside+=y-x;first=std::min(first,x-start);}
                raw+=l.matchLength;matched+=l.matchLength;
            }
            check(raw+tail==n && lit.data()+literal==out.lit);
            check(rep[0]==offsets[0] && rep[1]==offsets[1]);
            printf("%u,%u,%u,%u,%u,%u,%u,%zu,%u,%u,%u\n",family,trial,orbitMode,start,length,period,
                   gapVisits,size_t(out.sequences-seq.data()),matched,inside,first);
        }
    }
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"island failure %s\n",e.what());return 1;}
