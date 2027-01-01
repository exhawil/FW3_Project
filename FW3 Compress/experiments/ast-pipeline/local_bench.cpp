#include "../../AST/Gen2/src/ast/codec.hpp"
#include <chrono>
#include <atomic>
#include <random>
#include <thread>
#include <vector>
#include <cstdio>
#include <string_view>
using Vec=std::vector<Byte>;
int main(int argc,char** argv){
    const bool varied=argc==2 && std::string_view(argv[1])=="--varied";
    if(argc!=1 && !varied)return 2;
    std::mt19937 rng(88774);
    constexpr unsigned N=64;
    std::vector<Vec> src(N,Vec(eng::limit)),dst(N,Vec(eng::limit+4096));
    std::vector<std::pair<size_t,std::uint64_t>> results(N);
    auto dec=std::make_unique<Decoder>(); Vec out(eng::limit);
    std::puts("pattern,workers,trial,balanced,payload,refs,ms");
    // Dictionary entries with varying unique tails (0..3), a short period
    // (4), and two densities of adjacent copies (5..6).
    for(unsigned p=0;p<7;++p){
        unsigned eligible=0;
        for(auto& b:src){
            if(varied) {
                // Vary record alignment, density, and copy distance independently.
                const size_t width=96+rng()%900;
                constexpr unsigned portion[]{0,30,55,90,100,65,75};
                for(size_t i=0;i<b.size();i+=width) {
                    const auto n=std::min(width,b.size()-i);
                    size_t distance=width;
                    if(p==5 && i>=width*20)distance=width*(3+rng()%17);
                    if(p==6 && i>=width*2)distance=width/2+rng()%width;
                    const auto copied=i ? std::min(distance,n*portion[p]/100) : 0;
                    if(copied)std::copy_n(b.data()+i-distance,copied,b.data()+i);
                    for(size_t j=copied;j<n;++j)b[i+j]=rng()%3?Byte(32+rng()%95):Byte(rng());
                }
                eligible+=ast::analyze(b).recipe()==ast::Recipe::balanced;
                continue;
            }
            Vec dict(256*512);
            for(auto& x:dict)x=rng()%3?Byte(32+rng()%95):Byte(rng());
            for(size_t i=0;i<b.size();i+=512){
                auto len=p==0?384:p==1?208:p==2?80:16;
                size_t off=(rng()%256)*512;
                if(!p && i>=512 && i%2048)std::copy_n(b.data()+i-512,len,b.data()+i);
                else std::copy_n(dict.data()+off,len,b.data()+i);
                for(size_t j=len;j<512;++j)b[i+j]=rng()%3?Byte(32+rng()%95):Byte(rng());
            }
            if(p==4){
                unsigned k=193+rng()%768;
                for(unsigned i=k;i<b.size();++i)b[i]=b[i%k];
            }
            if(p==5 || p==6)for(size_t i=0;i<b.size();i+=512){
                auto len=p==5?320:480;
                if(i && i%4096)std::copy_n(b.data()+i-512,len,b.data()+i);
            }
            eligible+=ast::analyze(b).recipe()==ast::Recipe::balanced;
        }
        for(unsigned w:{1,20}){
            std::vector<std::unique_ptr<Encoder>> enc(w);
            for(auto& a:enc)a=std::make_unique<Encoder>();
            for(unsigned t=0;t<=3;++t){
                std::atomic<unsigned> cursor{0};
                std::vector<std::jthread> pool;
                auto start=std::chrono::steady_clock::now();
                for(unsigned k=0;k<w;++k)pool.emplace_back([&,k]{
                    for(unsigned i;(i=cursor++)<N;)results[i]=(*enc[k])(src[i],0,dst[i]);
                });
                pool.clear();
                auto ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
                size_t total=0,refs=0;
                for(unsigned i=0;i<N;++i){
                    auto [n,d]=results[i]; total+=n;
                    if(dst[i][0]==128)refs+=dst[i][5]+256*dst[i][6];
                    (*dec)(out,0,io::View(dst[i]).first(n),d);
                    require(out==src[i]);
                }
                if(t)std::printf("%u,%u,%u,%u,%zu,%zu,%.3f\n",p,w,t,eligible,total,refs,ms);
            }
        }
    }
}
