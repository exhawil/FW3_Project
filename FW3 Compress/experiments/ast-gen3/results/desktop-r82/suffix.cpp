// Include the exact Gen3 substitution emitted into scout.inc.
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <memory>
using BYTE=uint8_t;
using U32=uint32_t;
static unsigned MEM_readLE16(const BYTE* p){
    uint16_t x;std::memcpy(&x,p,2);return x;
}
template<bool initial,unsigned experiment>
static unsigned advance(const BYTE* first,unsigned at,U32 r0){
    const BYTE* p=first+at;
    const BYTE* q=p+2;
    const U32 lower=1,pos=at+1;
    uint64_t x;std::memcpy(&x,p,8);
#include "suffix.inc"
    return unsigned(q-p);
}
int main(){
    auto buf=std::make_unique<BYTE[]>(24);
    auto p=buf.get();
    size_t checked=0;
    for(unsigned at=0;at<=16;++at)for(unsigned d=1;d<=at+2;++d){
        for(unsigned pattern=0;pattern<65536;++pattern){
            p[at]=BYTE(pattern);
            p[at+1]=BYTE(pattern>>8);
            unsigned n=2;
            if(at+2>d && p[at+1]==p[at+1-d])--n;
            if(advance<true,650>(p,at,d)!=n || advance<false,573>(p,at,d)!=n ||
               advance<false,420>(p,at,d)!=n)return 1;
            if(n==1 && at>=d && p[at]==p[at-d])--n;
            if(advance<false,650>(p,at,d)!=n)return 2;
            ++checked;
        }
    }
    std::printf("%zu suffix cases (4 paths each) passed\n",checked);
}
