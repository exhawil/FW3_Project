#include "cmd-state.hpp"
#include <random>
using namespace streamlab;
struct Page{
    B* p,*first,*end;
    Page(){
        constexpr U span=(maxWire+4095)&~4095u;
        p=(B*)VirtualAlloc(nullptr,span+8192,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE);
        DWORD old;check(p && VirtualProtect(p,4096,PAGE_NOACCESS,&old));
        first=p+4096;end=first+span;check(VirtualProtect(end,4096,PAGE_NOACCESS,&old));
    }
    ~Page(){VirtualFree(p,0,MEM_RELEASE);}
};
static Entry tmp[maxCmd];
static Cmd cmd[maxCmd];
static B saved[maxWire];
#ifdef CMD_AHEAD
using Engine=Codec<29,8,4,true>;
#else
using Engine=Codec<29,8,4>;
#endif
static Engine enc,dec;
template<bool fast>size_t test(const B* start,U z,U n){
    U i=0;
    check(dec.expand<fast>(start,z,[&](U j,U l,U m,U d){
        check(j==i && i<n);auto& c=cmd[i++];
        check(l==c.literal && m==c.match && d==c.distance);
    })==n && i==n);
    return 1;
}
int main()try{
    Page page;std::mt19937 rng(1510);
    size_t ok=0,bad=0,transitions=0,corrupt=0;
    using T=State<8,4>;
    for(U f=1;f<=256;++f){
        T writer{},reader{};
        writer.count[0]=f;writer.count[1]=256-f;
        Stack b{saved+8};writer.setup<2>(b);U n=b.finish();
        Source s{saved+8,U(8*(n-1)+std::bit_width(saved[7+n])-1)};
        check(reader.load<2>(s) && !s.bits);
        for(U c=0;c<(f==256?1:2);++c)for(U i=256;i<512;++i){
            U state=i,len=writer.push(state,c);
            auto a=reader.dec.slot[state-256];
            check(a.symbol==c && a.bits==len && a.base+(i&((1u<<len)-1))==i-256);
            ++transitions;
        }
    }
    for(U trial=0;trial<512;++trial){
        U n=trial<160?trial:trial<192?maxCmd-(trial-160):rng()%8192;
        for(U i=0;i<n;++i){
            auto& c=cmd[i];
            switch(trial%6){
                case 0:c.literal=0;c.match=3;c.distance=1;break;
                case 1:c.literal=131071;c.match=131074;c.distance=4194304;break;
                case 2:c.literal=rng()%5;c.match=3+rng()%16;c.distance=1+rng()%5;break;
                case 3:c.literal=llBase[i%36];c.match=mlBase[i%53];c.distance=1u<<(i%23);break;
                case 4:c.literal=rng()%65536;c.match=3+rng()%65536;c.distance=1+rng()%4194304;break;
                default:c.literal=rng()%32;c.match=3+rng()%128;c.distance=i%3?1+rng()%4194304:4;
            }
        }
        U z=enc.encode(page.end-maxWire,tmp,cmd,n);check(z<=maxWire);
        std::memcpy(saved,page.end-maxWire,z);
        for(B* p:{page.first,page.end-z}){
            std::memcpy(p,saved,z);
            ok+=test<false>(p,z,n);ok+=test<true>(p,z,n);
            auto reject=[&](U bytes){
                auto ignore=[](U,U,U,U){};
                try{if(dec.expand<true>(p,bytes,ignore)==~0u){++bad;return;}}
                catch(const std::runtime_error&){++bad;return;}
                check(false);
            };
            reject(0);reject(1);
            if(n){
                reject(8);
                p[3]=255;reject(z);p[3]=saved[3];
                p[z-1]=0;reject(z);p[z-1]=saved[z-1];
                p[0]=p[1]=255;reject(z);p[0]=saved[0];p[1]=saved[1];
                // Arbitrary corruption need not fail without the frame
                // checksum. Exercise the reader with bounded storage.
                for(U j=0;j<4;++j){
                    U k=rng()%z;p[k]^=B(1u<<(rng()%8));
                    try{dec.expand<true>(p,z,[](U,U,U,U){});}catch(const std::runtime_error&){}
                    p[k]=saved[k];++corrupt;
                }
            }
        }
    }
    puts("transitions,restores,invalid,mutations");
    printf("%zu,%zu,%zu,%zu\n",transitions,ok,bad,corrupt);return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
