#include "duo-wide.hpp"
#include <chrono>
static void measure(unsigned frame,unsigned part,Input h,Input tokens,Input side){
    using Clock=std::chrono::steady_clock;
    using namespace wide;
    static Encoder enc;
    static Decoder dec;
    static B data[wide::limit],comp[wide::limit+3],gold[wide::limit+3],out[2*wide::limit+1];
    static B lookup[65536],dictionary[128];
    {
        std::memset(lookup,0,sizeof lookup);
        for(U i=0;i<64;++i){
            std::memcpy(dictionary+i*2,h.data()+2+3*i,2);
            lookup[dictionary[2*i]+256*dictionary[2*i+1]]=B(i+1);
        }
        dec.open(dictionary);
    }
    U sym[256];for(U j=0;j<256;++j)sym[j]=j;
    for(U j=0;j<64;++j)sym[h[1+3*j]]=256+j;
    size_t n=0,s=0;
    for(auto b:tokens){
        if(b==h[0])data[n++]=side[s++];
        else if(sym[b]<256)data[n++]=b;
        else{U k=2*(sym[b]-256);data[n++]=dictionary[k];data[n++]=dictionary[k+1];}
    }
    check(s==side.size());
    auto baseline=enc.write(gold,sizeof gold,data,n,lookup);
    check(baseline<=n+3);
    size_t raw=0;
    check(dec.read<4>(out,raw,gold,baseline)==baseline && raw==n && !memcmp(out,data,n));
    for(int t=-1;t<2;++t)for(unsigned j=0;j<8;++j){
        unsigned mode=(j+frame+part+3*(t+1))%8;
#ifdef WIDE_SCAN
        constexpr unsigned study[]={11,19,35,51,67,83,99,115};
        mode=study[mode];
#elif defined(WIDE_NATIVE)
        constexpr unsigned study[]={0,1,3,5,7,8,9,11};
        mode=study[mode];
#endif
        auto start=Clock::now();
        size_t bytes=0;
        switch(mode){
#define TRY(k) case k:bytes=enc.write<k>(comp,sizeof comp,data,n,lookup);break
#ifdef WIDE_SCAN
            TRY(19);TRY(35);TRY(51);TRY(67);TRY(83);TRY(99);TRY(115);
#else
            TRY(0);TRY(1);TRY(2);TRY(3);TRY(4);TRY(5);TRY(6);TRY(7);
#endif
#ifdef WIDE_NATIVE
            TRY(8);TRY(9);TRY(11);
#endif
#undef TRY
        }
        auto elapsed=std::chrono::duration<double,std::micro>(Clock::now()-start).count();
        check(bytes==baseline && !std::memcmp(comp,gold,bytes));
        printf("%u,%u,%zu,%zu,%d,%u,%.4f\n",frame,part,n,bytes,t,mode,elapsed);
    }
}
