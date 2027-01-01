#include "avx_support.hpp"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <random>
#include <string_view>
#include <vector>
extern "C" {
#include "common/huf.h"
decltype(HUF_compress4X_usingCTable) ast_literal_bits;
}
using Buffer=std::vector<BYTE>;
using Clock=std::chrono::steady_clock;

int main(int argc,char** argv) {
    if(!fw3::ast::engine::detail::supportsSequenceISA())return 77;
    const bool bench=argc==2 && std::string_view(argv[1])=="--bench";
    std::mt19937 random(99192);
    unsigned tests=0;
    if(bench)std::puts("alphabet,log,size,bytes,trial,writer,ns");
    for(unsigned alphabet:{2u,9u,32u,95u,192u,256u,257u,258u,259u}) {
        const auto symbols=std::min(alphabet,256u);
        // Short lanes reuse deep tables below so small inputs also reach
        // both sides of the 15-symbol batch boundary.
        for(unsigned pass=0;pass<(bench?1u:300u);++pass) {
            const size_t n=bench ? 131072 : pass>=100 ? pass-88 : pass<50 ? pass+12 :
                pass<58 ? 131072-(pass-50) : 1024+random()%130000;
            Buffer input(n),a(n*2+64),b(a.size());
            unsigned freq[256]{},workspace[HUF_CTABLE_WORKSPACE_SIZE_U32];
            for(auto& x:input) {
                x=BYTE(random()%symbols);
                if((pass%3)==0 && (random()&3)==0)x=0;
                if(alphabet>256 && random()%16<(alphabet==259?15u:2*(alphabet-251)))x=BYTE(random()%32);
                ++freq[x];
            }
            HUF_CElt table[HUF_CTABLE_SIZE_ST(255)]{};
            if(freq[0]==n)continue;
            const bool deep=pass>=100 && (alphabet==257 || alphabet==258);
            if(deep) {
                std::fill_n(freq,256,1u);
                freq[0]=512;
                freq[1]=256;
                if(alphabet==258)freq[2]=1024;
            }
            auto log=HUF_buildCTable_wksp(table,freq,symbols-1,alphabet==259?12:11,workspace,sizeof(workspace));
            if(HUF_isError(log))return 2;
            if(deep && log!=alphabet-247)return 5;
            auto encode=[&](int writer,size_t cap) {
                auto fn=writer?ast_literal_bits:HUF_compress4X_usingCTable;
                return fn((writer?b:a).data(),cap,input.data(),n,table,0);
            };
            const size_t bytes=encode(0,a.size());
            if(!bytes)return 3;
            const size_t bound=6+8+(((n+3)/4)*log+7)/8;
            for(size_t cap:{a.size(),n,size_t(0),size_t(16),size_t(17),bytes/2,bytes,
                            bytes+6,bytes+7,bytes+8,bytes+9,bound-1,bound,bound+1}) {
                std::fill_n(b.data()+cap,cap<b.size()?16:0,BYTE(165));
                auto old=encode(0,cap),now=encode(1,cap);
                if(old!=now || !std::equal(a.begin(),a.begin()+old,b.begin()) ||
                   (cap<b.size() && !std::all_of(b.begin()+cap,b.begin()+cap+16,[](BYTE x){return x==165;}))) {
                    std::fprintf(stderr,"alphabet=%u n=%zu log=%zu cap=%zu old=%zu now=%zu\n",
                                 alphabet,n,log,cap,old,now);
                    return 1;
                }
                ++tests;
            }
            if(!bench)continue;
            for(int trial=0;trial<10;++trial)for(int k=0;k<2;++k) {
                int writer=(trial+k)%2;
                auto start=Clock::now();
                for(int i=0;i<128;++i)if(encode(writer,a.size())!=bytes)return 4;
                auto ns=std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now()-start).count();
                std::printf("%u,%zu,%zu,%zu,%d,%d,%lld\n",alphabet,log,n,bytes,trial,writer,(long long)ns);
            }
        }
    }
    if(!bench)std::printf("%u stream comparisons passed\n",tests);
}
