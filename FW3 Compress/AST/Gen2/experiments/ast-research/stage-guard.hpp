// Compare the full bitstream to an unstaged writer. In particular, the
// low 16-bit SeqDef fields must give correct residuals on long lengths.
#include "cmd-pulse.hpp"
#include <random>
static Pulse decoder;
static Cmd plain[maxCmd];
static U cases,triples;
static B* first;
static B* end;
static void exercise(U n){
    SeqStore_t seq{};seq.sequencesStart=rows;seq.sequences=rows+n;
    for(U j=0;j<n;++j){
        U l=plain[j].literal,m=plain[j].match-3;
        if((l|m)>=65536){
            check(!seq.longLengthType && std::min(l,m)<65536);
            seq.longLengthPos=j;
            seq.longLengthType=l>=65536?ZSTD_llt_literalLength:ZSTD_llt_matchLength;
        }
        rows[j].litLength=uint16_t(l);rows[j].mlBase=uint16_t(m);
        rows[j].offBase=plain[j].distance+3;
    }
    U cap=n*12+2048;
    U z=model.write(reference,tmp,plain,n);
    check(z<=cap);
    B* p=(cases&1)?first:end-cap;
    std::memset(p,0xff,cap);
    U size=model.write<0,644>(p,tmp,Direct{&seq},n);
    check(size==z && !std::memcmp(p,reference,z));
    History h;
    U got=decoder.read<3694724>(p,z,[&](U j,U l,U m,U r){
        check(j<n && plain[j].literal==l && plain[j].match==m);
        U d=h.resolve(r);
        check(plain[j].distance==d);
        if(r>=3)h.c=h.b;
        if(r>=2)h.b=h.a;
        h.a=d;
    });
    check(got==n);++cases;triples+=n;
}
int main()try{
    auto space=(maxWire+4095)&~4095u;
    auto base=(B*)VirtualAlloc(nullptr,space+8192,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE);
    DWORD old;
    check(base && VirtualProtect(base,4096,PAGE_NOACCESS,&old));
    first=base+4096;end=first+space;
    check(VirtualProtect(end,4096,PAGE_NOACCESS,&old));
    exercise(0);
    // Test all representable literals and match bases independently.
    // Command tests need not form valid complete 128 KiB data blocks.
    for(U i=0;i<131072;++i){
        U d=(1u<<(i%22))+(i&15);
        plain[0]={i,3,d};exercise(1);
        plain[0]={0,i+3,d};exercise(1);
    }
    std::mt19937 gen(1635);
    for(U i=0;i<384;++i){
        U n=i<128?i+1:i<160?maxCmd-(i-128):1+gen()%5000;
        for(U j=0;j<n;++j){
            U x=gen(),y=gen();
            plain[j]={x&65535,3+(y&65535),1+(gen()&4194303)};
            if(i%3==1)plain[j]={0,3,1};
            if(i%3==2)plain[j]={x&63,3+(y&127),1+(gen()&31)};
        }
        if(i%3!=1){
            U index=gen()%n;
            if(i&1)plain[index].match+=65536;
            else plain[index].literal+=65536;
        }
        exercise(n);
    }
    check(VirtualFree(base,0,MEM_RELEASE));
    puts("cases,triples");
    printf("%u,%u\n",cases,triples);
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
