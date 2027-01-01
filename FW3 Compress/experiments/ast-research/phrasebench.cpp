// Standalone lab. The modified literal format cannot be used by the app.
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
#include "phrases.hpp"
static void test(){
    std::vector<Byte> x(phrases::max);
    uint32_t state=1701;
    std::vector<Byte> coded(phrases::max+1024);
    for(unsigned shape=0;shape<5;++shape){
        for(unsigned i=0;i<x.size();++i){
            state=state*1664525u+1013904223u;
            x[i]=shape==0?254:shape==1?Byte(state>>24):shape==2?Byte(i%43):
                 shape==3?Byte((i%1637)%73):i%2?254:Byte(state>>24);
        }
        for(unsigned m=1;m<=14;++m)for(size_t n:{0u,1u,3u,4u,5u,6u,255u,512u,4095u,4096u,4097u,16385u,131072u}){
            auto k=phrases::tokenize(m,x.data(),n);
            std::fill_n(phrases::w.literals.data(),n,0xcd);
            expect(phrases::restore(m,k,n));
            expect(!std::memcmp(x.data(),phrases::w.literals.data(),n));
        }
        for(unsigned m=15;m<=24;++m)for(size_t n:{512u,513u,514u,519u,520u,521u,525u,4097u,131072u}){
            if(m>=17){
                phrases::swapBits<false>(m,coded.data(),x.data(),n);
                phrases::swapBits<true>(m,phrases::w.literals.data(),coded.data(),n);
                expect(!std::memcmp(x.data(),phrases::w.literals.data(),n));
            }
            phrases::w.method=m;
            auto size=encodePhrases(coded.data(),coded.size(),x.data(),n);
            if(!size)continue;
            const Byte* ptr=nullptr;size_t len=0;
            std::fill_n(phrases::w.literals.data(),n,0xcd);
            expect(decodePhrases(coded.data(),size,&ptr,&len)==size);
            expect(len==n && !std::memcmp(x.data(),ptr,n));
        }
    }
}
int main(int argc,char**argv)try{
    test();
    if(argc==1)return 0;
    expect(argc==2 || argc==3);
    constexpr unsigned direct[]={0,1,2,3,4,5,6,7},stride[]={0,1,7,8,9,10,11,12,13,14};
    constexpr unsigned bitmap[]={0,1,7,15,16},pairs[]={0,7,17,18,19,20,21,22,23,24};
    std::span<const unsigned> methods=pairs;
    if(argc==3){
        if(!std::strcmp(argv[2],"--explicit"))methods=direct;
        else if(!std::strcmp(argv[2],"--stride"))methods=stride;
        else if(!std::strcmp(argv[2],"--bitmap"))methods=bitmap;
        else throw std::runtime_error("unknown experiment");
    }
    constexpr size_t limit=4u<<20;
    std::vector<Byte> src(limit),packed(limit+limit/8),dst(limit);
    std::unique_ptr<ZSTD_CCtx,decltype(&ZSTD_freeCCtx)> enc{ZSTD_createCCtx(),ZSTD_freeCCtx};
    std::unique_ptr<ZSTD_DCtx,decltype(&ZSTD_freeDCtx)> dec{ZSTD_createDCtx(),ZSTD_freeDCtx};
    auto us=[](auto duration){return std::chrono::duration<double,std::micro>(duration).count();};
    using Clock=std::chrono::steady_clock;
    puts("set,block,trial,mode,bytes,enc_us,dec_us,sections,literals,tokens,refs,copied");
    for(auto name:{"02-medium","01-easy","03-hard"}){
        for(unsigned i=0;i<16;++i){
            auto file=std::filesystem::path(argv[1])/name/("000"+std::to_string(i%4)+".bin");
            std::ifstream stream(file,std::ios::binary|std::ios::ate);
            expect(bool(stream));
            auto len=size_t(stream.tellg());
            expect(len>=limit);
            stream.seekg((len-limit)*(i/4)/3);
            expect(bool(stream.read((char*)src.data(),limit)));
            for(unsigned trial=0;trial<3;++trial)for(unsigned j=0;j<std::size(methods);++j){
                unsigned m=methods[(i*3+trial*3+j)%std::size(methods)];
                phrases::w.method=m;
                phrases::w.stats={};
                auto t=Clock::now();
                auto n=packProfile(enc.get(),src,packed);
                auto t1=Clock::now();
                std::fill(dst.begin(),dst.end(),0xcd);
                phrases::w.method=0;
                auto t2=Clock::now();
                expect(checked(ZSTD_decompressDCtx(dec.get(),dst.data(),limit,packed.data()+1,n-1))==limit);
                auto t3=Clock::now();
                expect(src==dst);
                auto& s=phrases::w.stats;
                printf("%s,%u,%u,%u,%zu,%.2f,%.2f,%zu,%zu,%zu,%zu,%zu\n",name,i,trial,m,n,us(t1-t),us(t3-t2),
                       s.sections,s.bytes,s.transformed,s.refs,s.copied);
            }
            fflush(stdout);
        }
    }
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
