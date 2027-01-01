#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <random>
#include <string_view>
extern "C" {
#include "common/huf.h"
decltype(HUF_buildCTable_wksp) ast_build_table;
}
using Histogram=std::array<unsigned,256>;
using Table=std::array<HUF_CElt,HUF_CTABLE_SIZE_ST(255)>;
using Clock=std::chrono::steady_clock;
int main(int argc,char** argv) {
    const bool bench=argc==2 && std::string_view(argv[1])=="--bench";
    std::mt19937 rng(11963);
    unsigned workspace[HUF_CTABLE_WORKSPACE_SIZE_U32],tests=0;
    if(bench)std::puts("profile,trial,writer,ns");
    for(unsigned profile=0;profile<(bench?8u:14u);++profile) {
        std::array<Histogram,128> counts{};
        std::array<unsigned,128> last{},logs{};
        auto build=[&](unsigned version,unsigned i,Table& t){
            auto fn=version?ast_build_table:HUF_buildCTable_wksp;
            return fn(t.data(),counts[i].data(),last[i],logs[i],workspace,sizeof(workspace));
        };
        for(unsigned batch=0;batch<(bench?1u:64u);++batch) {
            for(unsigned i=0;i<counts.size();++i) {
                unsigned symbols=bench ? (profile==0?16:profile==1?96:256) : 2+rng()%255;
                if(profile>=12)symbols=96+(batch*counts.size()+i)%161;
                auto& h=counts[i];
                h.fill(0);
                for(unsigned j=0;j<symbols;++j) {
                    switch(profile) {
                    case 0: case 1: h[j]=1+rng()%512;break;
                    case 2: h[j]=1+rng()%4;break;
                    case 3: h[j]=1+rng()%166;break;
                    case 4: h[j]=1+rng()%960;break;
                    case 5: h[j]=j%8 ? 0 : 1+rng()%1024;break;
                    case 6: h[j]=j<16?1u<<j:1;break;
                    case 7: h[j]=j<24?1000+rng()%2048:rng()%64;break;
                    case 8: h[j]=165+rng()%36;break;
                    case 9: h[j]=j==0 ? 192 : 165;break;
                    case 10: h[j]=j==0 ? 1023 : 1+rng()%3;break;
                    case 11: h[j]=j<2 ? 1 : rng()%2 ? 0 : 192+rng()%33;break;
                    case 12: h[j]=j>=4 && rng()%5==0 ? 1+rng()%7 : 0;break;
                    case 13: h[j]=j>=4 && rng()%3==0 ? 1+rng()%164 : 0;break;
                    }
                }
                if(profile==5)h[symbols-1]=1;
                if(profile>=12) {
                    h[0]=1;
                    h[symbols-1]=profile==12 ? 1 : 163+i%4;
                }
                last[i]=symbols-1;
                logs[i]=bench?11:8+rng()%5;
                if(profile>=8) {
                    unsigned bits=1;
                    while((1u<<bits)<symbols)++bits;
                    logs[i]=bits+rng()%(13-bits);
                }
                Table a{},b{};
                if(profile>=12) {a.fill(~size_t(0));b=a;}
                auto x=build(0,i,a),y=build(1,i,b);
                if(x!=y || HUF_isError(x) || a!=b) {
                    std::fprintf(stderr,"mismatch profile=%u batch=%u index=%u symbols=%u limit=%u result=%zu,%zu\n",
                        profile,batch,i,symbols,logs[i],x,y);
                    return 1;
                }
                ++tests;
            }
        }
        if(!bench)continue;
        for(unsigned trial=0;trial<10;++trial)for(unsigned j=0;j<2;++j) {
            auto v=(j+trial)%2;
            Table t{};
            auto start=Clock::now();
            for(unsigned loop=0;loop<32;++loop)for(unsigned i=0;i<counts.size();++i)
                if(HUF_isError(build(v,i,t)))return 2;
            auto ns=std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now()-start).count();
            std::printf("%u,%u,%u,%lld\n",profile,trial,v,(long long)ns);
        }
    }
    if(!bench)std::printf("%u Huffman tables matched\n",tests);
}
