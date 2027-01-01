#include "stream/engine.hpp"
#include <cstdio>
#include <random>
using namespace ast3;
struct NoCodec{
    explicit NoCodec(int&){}
    size_t pack(View,Out){throw std::logic_error("unexpected DLL");}
    void unpack(View,Out){throw std::logic_error("unexpected DLL");}
};
int main()try{
    int dummy=0;
    auto worker=std::make_unique<Engine<NoCodec>>(dummy);
    std::mt19937 gen(111);
    std::vector<B> src(131072),dst(131104),buf(header+room);
    unsigned total=0,used=0,rejected=0;
    for(size_t k=0;k<6400;++k){
        size_t n=k<2048?k: k<4096 ? 131071-(k-2048) :gen()%131072;
        for(size_t i=0;i<n;++i)src[i]=B(gen()%((k%3==0)?256:(k%3==1)?16:3));
        View x{src.data(),n};
        Out y{dst.data()+16,n};
        std::fill(dst.begin(),dst.begin()+16,0xa5);
        std::fill(dst.begin()+16+n,dst.end(),0x5a);
        auto z=worker->encode(x,buf,probe(x),true);
        need(z<=n+header+8);
        worker->decode(View(buf).first(z),y);
        need(std::equal(x.begin(),x.end(),y.begin()));
        ++total;
        if(buf[11]==Short){
            ++used;
            auto reject=[&](size_t len,U size){
                auto written=seal(buf,Short,size,len-header);
                try{worker->decode(View(buf).first(written),{dst.data()+16,size});}
                catch(const std::runtime_error&){++rejected;return;}
                throw std::logic_error("accepted damage");
            };
            reject(z-1,U(n));                        // truncated bitstream
            reject(z+1,U(n));                        // trailing bytes
            buf[header]^=1;reject(z,U(n));buf[header]^=1;
            if(n>96)reject(z,U(n-1));
            reject(z,U(n+1));dst[16+n]=0x5a;
        }
        for(size_t i=0;i<16;++i)need(dst[i]==0xa5 && dst[16+n+i]==0x5a);
    }
    need(used>2000);
    printf("checked=%u compressed=%u rejected=%u\n",total,used,rejected);
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
