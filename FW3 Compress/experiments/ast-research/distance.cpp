// Standalone lab. The modified offset format cannot be used by the app.
#define ZSTD_STATIC_LINKING_ONLY
#include <zstd.h>
#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <span>
#include <stdexcept>
#include <vector>
#if defined(__AVX2__) || defined(_M_AVX2)
#include <immintrin.h>
#endif
using Byte=unsigned char;
using Input=std::span<const Byte>;
using Output=std::span<Byte>;
static void expect(bool ok){if(!ok)throw std::runtime_error("roundtrip mismatch");}
static size_t checked(size_t n){if(ZSTD_isError(n))throw std::runtime_error(ZSTD_getErrorName(n));return n;}
#include "routing.hpp"
#include "distance.hpp"
static void test(){
    using namespace distance;
    for(unsigned m=0;m<=10;++m){
        state.profile=m;labStart();
        for(unsigned i=0;i<=(4u<<20);++i){
            unsigned d=i?i:1;
            auto sym=labCode(d+3,std::bit_width(d+3)-1,i?1:0);
            auto bits=labBits(sym);
            expect(bits>=2 && sym<=31);
            auto value=labValue(sym,d+3,i?1:0)&((1u<<bits)-1);
            if(sym<23)value+=(1u<<bits)-3;
            expect(labDistance(sym,value)==d);
        }
    }
}
int main(int argc,char**argv)try{
    test();
    if(argc==1)return 0;
    expect(argc==2);
    constexpr size_t limit=4u<<20;
    std::vector<Byte> src(limit),packed(limit+limit/8),dst(limit);
    std::unique_ptr<ZSTD_CCtx,decltype(&ZSTD_freeCCtx)> enc{ZSTD_createCCtx(),ZSTD_freeCCtx};
    std::unique_ptr<ZSTD_DCtx,decltype(&ZSTD_freeDCtx)> dec{ZSTD_createDCtx(),ZSTD_freeDCtx};
    auto us=[](auto duration){return std::chrono::duration<double,std::micro>(duration).count();};
    using Clock=std::chrono::steady_clock;
    puts("set,block,trial,mode,bytes,enc_us,dec_us,explicit,adjusted,bits_saved");
    for(auto name:{"02-medium","01-easy","03-hard"}){
        for(unsigned i=0;i<16;++i){
            auto file=std::filesystem::path(argv[1])/name/("000"+std::to_string(i%4)+".bin");
            std::ifstream stream(file,std::ios::binary|std::ios::ate);
            expect(bool(stream));
            auto len=size_t(stream.tellg());
            expect(len>=limit);
            stream.seekg((len-limit)*(i/4)/3);
            expect(bool(stream.read((char*)src.data(),limit)));
            constexpr unsigned methods[]={0,1,2,3,4,5,6,7,8,9,10};
            for(unsigned trial=0;trial<3;++trial)for(unsigned j=0;j<std::size(methods);++j){
                unsigned m=methods[(i*3+trial*3+j)%std::size(methods)];
                auto& s=distance::state;s.profile=m;
                s.total=s.hits=s.bits=0;
                auto t=Clock::now();
                auto n=packProfile(enc.get(),src,packed);
                auto t1=Clock::now();
                std::fill(dst.begin(),dst.end(),0xcd);
                packed[0]=Byte(m);s.profile=packed[0];
                auto t2=Clock::now();
                expect(checked(ZSTD_decompressDCtx(dec.get(),dst.data(),limit,packed.data()+1,n-1))==limit);
                auto t3=Clock::now();
                expect(src==dst);

                printf("%s,%u,%u,%u,%zu,%.2f,%.2f,%llu,%llu,%llu\n",name,i,trial,m,n,us(t1-t),us(t3-t2),
                       s.total,s.hits,s.bits);
            }
            fflush(stdout);
        }
    }
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
