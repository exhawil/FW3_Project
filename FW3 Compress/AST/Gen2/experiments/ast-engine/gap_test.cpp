#include <chrono>
#include <cstdio>
#include <random>
#include <vector>
extern "C" {
#include "compress/zstd_fast.h"
decltype(ZSTD_fillHashTable) ast_fill_gap_index;
}

int main(int argc,char**) {
    std::mt19937 rng(31031);
    std::vector<BYTE> src(1u<<20);
    std::vector<U32> expected(1u<<15),actual(expected);
    ZSTD_MatchState_t ms{};
    ms.window.base=src.data();
    ms.cParams.hashLog=15;
    unsigned tests=0;
    for(unsigned alphabet:{1,4,256}) {
        for(auto& b:src)b=BYTE(rng()%alphabet);
        for(unsigned width:{4,5,6,7,8}) {
            ms.cParams.minMatch=width;
            for(unsigned n=0;n<=(width==6?1536:32);++n) {
                const U32 pos=alphabet==4?U32(src.size()-n):32+rng()%(src.size()-n-32);
                const auto end=src.data()+pos+n;
                ms.nextToUpdate=pos;
                ms.hashTable=expected.data();
                ZSTD_fillHashTable(&ms,end,ZSTD_dtlm_fast,ZSTD_tfp_forCCtx);
                ms.hashTable=actual.data();
                ast_fill_gap_index(&ms,end,ZSTD_dtlm_fast,ZSTD_tfp_forCCtx);
                if(ms.nextToUpdate!=pos || expected!=actual) {
                    std::fprintf(stderr,"width %u span %u alphabet %u\n",width,n,alphabet);
                    return 1;
                }
                ++tests;
            }
        }
    }
    std::fprintf(stderr,"%u tables matched\n",tests);
    if(argc<2)return 0;
    ms.cParams.minMatch=6;
    std::puts("span,variant,trial,ns");
    for(unsigned n:{32,128,512,1024}) {
        for(unsigned t=0;t<=8;++t)for(unsigned k=0;k<2;++k) {
            const bool candidate=(k+t)%2;
            const auto fn=candidate?ast_fill_gap_index:ZSTD_fillHashTable;
            constexpr unsigned rounds=65536;
            const auto start=std::chrono::steady_clock::now();
            for(unsigned i=0;i<rounds;++i) {
                ms.nextToUpdate=(i*513u)%((1u<<20)-1024);
                fn(&ms,src.data()+ms.nextToUpdate+n,ZSTD_dtlm_fast,ZSTD_tfp_forCCtx);
            }
            const auto elapsed=std::chrono::steady_clock::now()-start;
            if(t)std::printf("%u,%d,%u,%.3f\n",n,int(candidate),t,
                std::chrono::duration<double,std::nano>(elapsed).count()/rounds);
        }
    }
}
