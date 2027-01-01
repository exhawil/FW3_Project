#include "adapter.hpp"
#include "cmd-native.cpp"
#include <random>
using namespace streamlab;
extern "C" bool consumeDirect(const SeqStore_t*){return true;}
static Cmd input[maxCmd];
static B reference[maxWire];
static Engine independent;
static Entry work[maxCmd];
static U tests=0,calls=0,longCases=0,spills=0;
static W commands=0;
static B* end;
static SeqStore_t store;
static SeqDef dummy;
static void exercise(U count){
    auto z=independent.write(reference,work,input,count);
    check(z<=maxWire);
    size_t bound=12*size_t(count)+2048;
    for(size_t cap:{bound,size_t(z),size_t(z-1)}){
        auto tape=linked::beginTape(&store);
        for(U j=0;j<count;++j){
            auto [l,m,d]=input[j];
            linked::put(tape,l,d,m);
        }
        check(tapeCount(&store)==count && store.sequences==store.sequencesStart);
        auto dst=end-cap;
        std::memset(dst,0x97,cap);
        U rep[3]={1,4,8};
        auto n=commandWrite(dst,cap,&store,rep);
        if(cap<z)check(n==size_t(-1));
        else check(n==z && !std::memcmp(reference,dst,n));
        check(tapeCount(&store)==0);
        ++calls;
    }
    ++tests;commands+=count;
}
int main()try{
#ifdef CMD_TIER
    using Layout=tier::Layout<tier::selected>;
    for(U v=0;v<131072;++v){
        auto test=[&](const tier::Book& book,U code,U bias){
            U i=code&255,w=code>>8;
            check(i<book.size && w==book.bits[i]);
            check(book.base[i]+(v&((1u<<w)-1))==v+bias);
        };
        test(Layout::gap,Layout::gap.classify(v),0);
        test(Layout::zero,Layout::match(0,v),3);
        test(Layout::positive,Layout::match(1,v),3);
    }
#endif
    const size_t size=(maxWire+4095)&~4095u;
    auto buffer=(B*)VirtualAlloc(nullptr,size+4096,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE);
    DWORD old;
    check(buffer && VirtualProtect(buffer+size,4096,PAGE_NOACCESS,&old));end=buffer+size;
    store.sequencesStart=store.sequences=&dummy;
    exercise(0);
    std::mt19937 rng(1645);
    for(U i=0;i<2048;++i){
        U n=i<16?maxCmd-i:1+rng()%512;
        for(U j=0;j<n;++j){
            auto& t=input[j];
            t={0,3,1};
            if(i<16){t.distance=1+(j%4);continue;}
            t.literal=rng()%64;t.match=3+rng()%160;t.distance=1+(rng()&0x3fffff);
            if(j%3==1)t.distance=input[j-1].distance;
            if(j%7==5)t.distance=input[j-3].distance;
        }
        exercise(n);
    }
    for(U i=65536;i<=131069;i+=31){
        input[0]={i,3,4194303};exercise(1);
        input[0]={0,i+3,4194303};exercise(1);longCases+=2;
    }
    for(U j=0;j<512;++j)input[j]={64,131,4194303-j};
    exercise(512);spills+=512;
    check(VirtualFree(buffer,0,MEM_RELEASE));
    puts("mode,tests,commands,writes,long,spills");
    printf("%u,%u,%llu,%u,%u,%u\n",LINK_SLOT,tests,commands,calls,longCases,spills);
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
