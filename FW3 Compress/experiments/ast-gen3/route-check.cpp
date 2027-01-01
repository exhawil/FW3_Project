#define wmain bench_entry
#include "bench.cpp"
#undef wmain
#include "route-run.hpp"
int wmain(int argc,wchar_t** argv) try{
    need(argc==2);RouteApi api(argv[1]); RouteBase base(api);
    std::mt19937 gen(233716);
    Bytes mem(frame+64),packet(room),restored(frame);
    for(U k=0;k<4096;++k){
        size_t n=k<64?131040+k:k<128?frame-(k-64):128+gen()%(frame-127);
        auto x=Out(mem).subspan(k%64,n);
        U num=0;
        for(U i=0;i<32;++i){
            auto p=x.data()+i*(n-128)/31;
            for(U j=0;j<128;++j){
                B v=B(gen());
                switch(k%8){
                case 0:v=B(k/8);break;
                case 1:v=num<k%65?1:32;break;
                case 2:v=num<2047+k%3?126:0;break;
                case 3:v=num<32?31:num<2080?32:127;break;
                case 4:v=num<33?1:126;break;
                case 5:v=B(32+gen()%95);break;
                case 6:v=num<2048?32:B(9+gen()%2);break;
                }
                ++num;p[j]=v;
            }
        }
        auto e=echoes(x);
        need(textMix(x)==(n>=131072 && e.ascii>=2048 && e.low-e.zeros<=32));
        if(n>=131072)need(hasPairs(x)==(e.pairs>=32));
    }
    puts("4096 SIMD and scalar checks passed");
    for(auto n:{131071u,131072u,131073u,262144u,4194303u,4194304u}){
        for(U kind=0;kind<6;++kind){
            auto x=Out(mem).first(n);
            for(size_t i=0;i<n;++i){
                B c=B(32+gen()%95);
                x[i]=kind==0?B(gen()):kind==1?B(i%2?0:c):kind==2?B(i%2?128+gen()%128:c):
                     kind==3?B(i%2?0:'A'+i%24):kind==4?B(i%2?127:c):B(i%1024?32:13);
            }
            printf("%u,%u,%u",n,kind,U(textMix(x)));
            for(U arm=0;arm<5;++arm){
                api.arm=arm;
                auto size=base.pack(x,packet);
                std::fill_n(restored.data(),n,0xcc);
                base.unpack(View(packet).first(size),Out(restored).first(n));
                need(!std::memcmp(x.data(),restored.data(),n));
                printf(",%zu",size);
            }
            puts("");
        }
    }
    puts("180 round trips passed");
    return 0;
}catch(...){return 1;}
