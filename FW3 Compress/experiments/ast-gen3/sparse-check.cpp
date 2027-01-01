#define wmain bench_entry
#include "bench.cpp"
#undef wmain
#include "sparse.hpp"
using Fn=size_t(*)(View,Out,std::vector<U>&,bool);
int wmain(int argc,wchar_t** argv)try{
    need(argc==2);
    Api api(argv[1]);DuoBase decoder(api);
    std::mt19937 gen(0x573172);
    Fn fn[]={sparse::encode<0>,sparse::encode<14>,sparse::encode<30>,sparse::encode<14|128>,sparse::encode<30|128>};
    size_t tests=0,saved=0,bad=0,kept=0;
    std::vector<U> slots;
    for(U trial=0;trial<384;++trial){
        const U n=trial<128?131072+trial:trial<256?frame-(trial-128):131072+gen()%(frame-131072);
        auto inputPad=gen()%64,packetPad=gen()%64;
        Bytes src(n+inputPad),buf(n+13+packetPad),out(n);
        auto x=Out(src).last(n);auto y=Out(buf).last(n+13);
        for(U k=0;k+4<=n;k+=4)put(x.data()+k,U(gen()));
        U d=1+gen()%(n/3);
        U stop=n-gen()%53;
        if(trial%8==0)std::fill_n(x.data(),n,B(trial));
        else if(trial%8!=1){
            if(trial%8==2)d=1+gen()%31;
            if(trial%8==3)d=n/2;
            for(U k=d;k<stop;){
                U gap=gen()%(trial%8==4?1024:43);
                k=std::min(stop,k+gap);
                U end=std::min(stop,k+U(8+gen()%128));
                for(;k<end;++k)x[k]=x[k-d];
            }
            if(trial%8==5){
                for(U k=0;k<n;k+=4096)std::fill_n(x.data()+k,std::min(n-k,96u),B(0));
            }
            if(trial%8==6){
                for(U k=0;k<n;k+=16)x[k]=0;
            }
            if(trial%8==7){
                for(U k=0;k<n;k+=512)std::fill_n(x.data()+k,std::min(n-k,24u),B(0));
            }
        }
        auto original=hash(x);
        Bytes wires[5];
        for(int nt=0;nt<2;++nt)for(int m=0;m<5;++m){
            auto z=fn[m](x,y,slots,nt!=0);need(z<=n+13);
            if(m==1){
                need(z<=wires[0].size());saved+=wires[0].size()-z;
                kept+=z<wires[0].size();
            }
            if(nt)need(z==wires[m].size() && !std::memcmp(y.data(),wires[m].data(),z));
            else wires[m].assign(y.begin(),y.begin()+z);
            if(m>=3)need(wires[m]==wires[m-2]);
            std::fill(out.begin(),out.end(),0xcc);
            decoder.unpack(y.first(z),out);
            need(!std::memcmp(out.data(),x.data(),n));
            ++tests;
            auto reject=[&](size_t len){
                need(api.unpack(decoder.ctx,y.data(),len,out.data(),n)==0);
                ++bad;
            };
            if(!nt){
                y[1]^=1;reject(z);y[1]^=1;
                reject(z-1);
                if(y[9]==244){
                    auto old=y[13];y[13]&=0xfc;reject(z);y[13]=old;
                }
            }
        }
        need(hash(x)==original);
    }
    printf("384 inputs, %zu restores, %zu corruptions rejected, %zu improvements (%zu B across both store paths)\n",tests,bad,kept,saved);
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
