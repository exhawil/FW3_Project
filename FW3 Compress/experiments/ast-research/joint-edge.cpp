// Isolate rank-coded command sections. Synthetic triples include
// lengths and offsets not necessarily producible in one 128 KiB block.
#include "cmd-pulse.hpp"
#include "ticket.hpp"
#include <random>
using namespace streamlab;
static Pulse decoder;
static Weave<2,false> writer;
static Entry tmp[maxCmd+1];
static Cmd input[maxCmd];
static B normal[maxWire+8],integrated[maxWire+8];
#ifdef CMD_CHANNEL
static constexpr U gaps=33,lengths=4,offsetBase=320,counters=448;
#else
static constexpr U gaps=jointgap::size,lengths=3,offsetBase=256,counters=416;
#endif
static U symbols[gaps];
struct Commands{
    const Cmd& operator[](U j)const{return input[j];}
    const Cmd& low(U j)const{return input[j];}
};
struct Tape{
    U freq[counters],a,b,c,extra,size;
    Entry tokens[maxCmd];
    U high[maxCmd];
    void prepare(Weave<2,false>& m)const{
        std::copy_n(freq,gaps,m.ll.count);
        for(U i=0;i<lengths;++i)std::copy_n(freq+64+i*64,42,m.ml[i].count);
        for(U i=0;i<4;++i)std::copy_n(freq+offsetBase+i*32,27,m.off[i].count);
    }
};
static Tape tape;
struct Packed{
    void prepare(Weave<2,false>& m)const{tape.prepare(m);}
    Entry token(U j)const{return tape.tokens[j];}
    U upper(){check(tape.extra);return tape.high[--tape.extra];}
};
static U failures=0,tests=0;
static W triples=0;
static void test(U n){
    ++tests;triples+=n;
    auto bytes=writer.write<0,644>(normal,tmp,Commands{},n);
    check(bytes<=maxWire);
    std::fill_n(tape.freq,counters,0);tape.a=1;tape.b=4;tape.c=8;tape.extra=tape.size=0;
    for(U j=0;j<n;++j){
        auto v=input[j];
        ticket::put<23>(&tape,v.literal,v.distance,v.match);
        check(tape.tokens[j].l<gaps);
        ++symbols[tape.tokens[j].l];
    }
    auto made=writer.write<0,644>(integrated,nullptr,Packed{},n);
    check(!tape.extra && made==bytes && !std::memcmp(normal,integrated,bytes));
    U at=0;History h;
    auto count=decoder.read<3694724>(integrated,bytes,[&](U j,U g,U len,U rank){
        check(j==at++ && j<n);
        U dist=h.resolve(rank);
        check(h.rank(dist)==rank && input[j].distance==dist && input[j].literal==g && input[j].match==len);
        if(rank>2)h.c=h.b;
        if(rank>1)h.b=h.a;
        h.a=dist;
    });
    check(at==n && count==n);
    auto reject=[&](U length){
        auto got=decoder.read<3694724>(integrated,length,[](U,U,U,U){});
        check(got==~0u);++failures;
    };
    reject(1);
    if(n){
        reject(8);
        auto end=integrated[bytes-1];integrated[bytes-1]=0;
        reject(bytes);integrated[bytes-1]=end;
#ifdef CHANNEL_POOL
        const U marker=integrated[0]+256u*integrated[1];
        check(marker==n || (n<=channel::Limit && marker==n+channel::Mark));
        if(n==channel::Limit && !input[0].literal && !input[n-1].literal && !input[1].literal)
            check(marker==65535);
        integrated[0]=integrated[1]=0;
#else
        integrated[0]=integrated[1]=255;
#endif
        reject(bytes);
    }
}
int main()try{
    test(0);
    for(U g=0;g<24;++g)for(U len:{3u,4u,5u,6u,7u,34u,258u,65538u,131072u})
        for(U d:{1u,2u,3u,4u,5u,8u,9u,4194303u}){
            input[0]={g,len,d};test(1);
        }
    std::mt19937 rng(1875);
    for(U n:{2u,3u,4u,5u,11u,12u,13u,127u,128u,129u,4095u,4096u,
#ifdef CHANNEL_POOL
             channel::Limit-1,channel::Limit,channel::Limit+1,
#endif
             maxCmd-1,maxCmd}){
        for(U mode=0;mode<6;++mode){
            History h;
            for(U j=0;j<n;++j){
                U g=mode==0?0:mode==1?j%12:mode==2?rng()%131072:rng()%32;
                U d=mode<2?(g?h.a:h.b):mode==3?h.c:1+rng()%4194304;
                U len=mode==4?4:mode==5?5:3+rng()%131070;
                input[j]={g,len,d};
                U r=h.rank(d);
                if(r>2)h.c=h.b;
                if(r>1)h.b=h.a;
                h.a=d;
            }
            test(n);
        }
    }
    for(U i=0;i<gaps;++i)check(symbols[i]);
    puts("sections,triples,symbols,rejected");
    printf("%u,%llu,%u,%u\n",tests,triples,gaps,failures);
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
