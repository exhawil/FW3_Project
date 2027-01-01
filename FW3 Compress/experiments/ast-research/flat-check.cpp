// Standalone differential test. Compile with ASan, both scalar and AVX2.
#include <algorithm>
#include <bit>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <span>
#include <stdexcept>
#include <vector>
#if defined(__AVX2__) || defined(_M_AVX2)
#include <immintrin.h>
#endif
using Byte=unsigned char;
using Input=std::span<const Byte>;
using Output=std::span<Byte>;
constexpr size_t limit=4u<<20;
static void expect(bool ok){if(!ok)throw std::runtime_error("flat check failed");}
#define XXH_INLINE_ALL
#include <xxhash.h>
#include "islands.hpp"
#include "flat.hpp"
int main(){
    uint32_t state=9371711;
    auto random=[&](){state^=state<<13;state^=state>>17;state^=state<<5;return state;};
    std::vector<uint32_t> table(flat::entries);
    size_t rounds=0,refs=0;
    for(unsigned i=0;i<1024;++i){
        size_t n=i<256?i+1:i<512?1024*(1+i%32)+i%67-33:512+random()%131072;
        size_t align=i%64;
        std::vector<Byte> src(n),control(n+13),packed(n+13+align),out(n+63-align);
        for(auto& b:src)b=Byte(random());
        if(n>=512 && i%4){
            src[0]=0;
            if(i%4==1){
                size_t p=n-39;
                std::memcpy(src.data()+p,src.data(),8+i%17);
                src[p+8+i%17]^=1;
            }else if(i%4==2){
                size_t p=64+random()%(n-192);
                for(size_t j=p;j<std::min(n,p+251);++j)src[j]=src[j-p];
                std::fill(src.end()-113,src.end(),Byte(0));
            }else{
                for(size_t j=0;j<n;j+=5)src[j]=0;
                for(size_t j=4093;j+89<n;j+=1029)
                    std::memcpy(src.data()+j,src.data(),89);
            }
        }
        auto size=10+islands::pack(139,src,Output(control).subspan(10),table);
        control[0]=151;control[9]=139;
        auto hash=XXH3_64bits(src.data(),n);
        for(unsigned j=0;j<8;++j)control[j+1]=Byte(hash>>(8*j));
        auto count=islands::get(control.data()+10);refs+=count;
        for(unsigned m:{212,213,214})for(bool parallel:{false,true}){
            auto dst=Output(packed).subspan(align);
            std::fill(packed.begin(),packed.end(),Byte(0xcd));
            auto used=flat::seal(src,dst,table,m,parallel);
            expect(size==used && !std::memcmp(dst.data(),control.data(),used));
            auto encoded=Input(dst).first(used);
            auto restored=Output(out).last(n);
            std::fill(out.begin(),out.end(),Byte(0xcd));
            if(count)flat::restoreGaps(encoded,restored);
            else flat::open(encoded,restored,m);
            expect(!std::memcmp(restored.data(),src.data(),n));
            if(align)expect(packed[align-1]==0xcd);
            if(align<63)expect(out[62-align]==0xcd);
            ++rounds;
        }
    }
    printf("passed=%zu records=%zu\n",rounds,refs);
}
