// Deliberately scalar reference, including the short-frame path.
static uint64_t originalWeight(View x){
    if(x.size()<64)return x.size();
    U count=0;
    for(size_t i=0;i<5;++i){
        auto off=i*(x.size()-64)/4;
        for(U k=0;k<64;k+=8){
            bool ascii=true;
            for(U b=0;b<8;++b)ascii&=x[off+k+b]<128;
            count+=ascii || !x[off+k+1] || !x[off+k+6];
        }
    }
    return (1+std::min<U>(count,20))*x.size();
}
static uint64_t scalar(View x){
    if(x.size()<128)return originalWeight(x);
    U dup=0;
    for(size_t i=0;i<8;++i){
        bool seen[64]{};
        auto offset=i*(x.size()-128)/7;
        for(U k=0;k<128;k+=4){
            U word=0;
            for(U t=0;t<4;++t)word+=U(x[offset+k+t])<<(8*t);
            U key=(word*2654435761u)>>26;
            dup+=seen[key];seen[key]=true;
        }
    }
    return uint64_t(320-dup)*x.size();
}
int wmain()try{
    static_assert((320ull+8*21)*frame<=UINT32_MAX);
    U state=37374;
    auto draw=[&](){state^=state<<13;state^=state>>17;state^=state<<5;return state;};
    U tests=0,shorts=0,repeated=0;
    for(U m=0;m<8;++m)for(U i=1;i<=283;++i){
        U n=i<=257?i:i<=260?4095+i-258:i<=263?262143+i-261:i<=280?262145+draw()%(frame-262145):U(frame-283+i);
        Edge data(n);
        for(U k=0;k<n;++k){
            U v=draw();
            data.data[k]=m==0?0:m==1?255:m==2?B(v):m==3?B(v&127):m==4?B(k):m==5?B(k/16):m==6?B(k%4?v:0):B(k%8?v:255);
        }
        Job j;j.raw=data.data;j.borrow.length=draw()%(n+1);
        auto x=scalar(j.raw),y=originalWeight(j.raw);
        auto r=rankJob<true>(j);
        need(x==r && y==weight(j.raw) && x+8*y==r+8*weight(j.raw));
        ++tests;shorts+=n<128;repeated+=x<160*n;
    }
    std::puts("checks,short,repeated");
    std::printf("%u,%u,%u\n",tests,shorts,repeated);
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
