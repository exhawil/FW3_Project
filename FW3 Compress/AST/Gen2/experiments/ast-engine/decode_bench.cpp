// Compare two x64 block decoders with the same engine, CPU features and frames.
#include "engine.hpp"
#include "avx_support.hpp"
#include <algorithm>
#include <atomic>
#include <barrier>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <thread>
#include <vector>
extern "C" {
#include "zstd_decompress_block.h"
decltype(ZSTD_decompressBlock_internal) ast_avx_ZSTD_decompressBlock_internal;
decltype(ZSTD_decompressBlock_internal) ast_ref_ZSTD_decompressBlock_internal;
}
using namespace fw3::ast::engine;
using Buffer=std::vector<Byte>;
static bool candidate;
extern "C" size_t ast_dispatch_block(ZSTD_DCtx* ctx,void* out,size_t capacity,
                                    const void* src,size_t size,streaming_operation mode) {
    const auto fn=candidate?ast_avx_ZSTD_decompressBlock_internal:ast_ref_ZSTD_decompressBlock_internal;
    return fn(ctx,out,capacity,src,size,mode);
}
#ifdef AST_REP_COMPARE
int main(int argc,char** argv){
    if(argc>2)return 1;
    const bool holdout=argc==2;
#else
int main(){
    constexpr bool holdout=false;
#endif
    if(!detail::supportsSequenceISA())return 77;
    std::mt19937 rng(12821);
#ifdef AST_LITERAL_DECODE_BENCH
    constexpr unsigned alphabet[]={16,32,48,64,80,95,128};
    constexpr unsigned count=32,patterns=sizeof(alphabet)/sizeof(alphabet[0]);
#else
    constexpr unsigned patterns=4;
#ifdef AST_REP_COMPARE
    const unsigned count=holdout?32:64;
#else
    constexpr unsigned count=64;
#endif
#endif
    constexpr unsigned n=limit;
    const unsigned trials=holdout?12:8;
    std::puts("pattern,workers,trial,candidate,ms");
    for(unsigned pattern=0;pattern<patterns;++pattern) {
        Buffer input(n*count),decoded(n*count);
#ifdef AST_LITERAL_DECODE_BENCH
        for(auto& b:input)b=Byte(32+rng()%alphabet[pattern]);
#else
#ifdef AST_REP_COMPARE
        if(holdout) {
            if(!pattern) {
                // First 32 MiB of a separate, user-supplied source corpus.
                auto file=std::fopen(argv[1],"rb");
                if(!file)return 1;
                const auto read=std::fread(input.data(),1,input.size(),file);
                std::fclose(file);
                if(read!=input.size())return 2;
            } else {
                constexpr size_t offsets[]={127,497,1709,521,251,1532,5013,51377};
                size_t i=0,idx=0;
                while(i<input.size()) {
                    if(i<65536 || rng()%5==0){input[i++]=Byte(rng()); continue;}
                    idx=(idx+(rng()%100<50?0:1+rng()%2))%(pattern==1?2:pattern==2?3:8);
                    const size_t d=offsets[idx]-(rng()%11==0?1:0);
                    const size_t len=4+rng()%(pattern==1?12:pattern==2?32:52);
                    for(unsigned j=0;j<len && i<input.size();++j,++i)input[i]=input[i-d];
                }
            }
        } else
#endif
        {
            Buffer dict(512 * 96);
            for (auto &b : dict)
                b = Byte(rng());
            for (size_t pos = 0; pos < input.size();) {
                unsigned key = rng() % 512, run = pattern == 0   ? 16 + key % 80
                                                  : pattern == 1 ? 5 + key % 16
                                                  : pattern == 2 ? 3 + key % 7
                                                                 : 257 + key % 1024;
                unsigned unique = rng() % (pattern == 0 ? 7 : pattern == 1 ? 12 : pattern == 2 ? 32 : 4);
                for (unsigned j = 0; j < run && pos < input.size(); j++)
                    input[pos++] = dict[key * 96 + j % 96];
                for (unsigned j = 0; j < unique && pos < input.size(); j++)
                    input[pos++] = Byte(rng());
            }
        }
#endif
        std::vector<Buffer> frames(count,Buffer(n+header));
        Engine encoder;
        for(unsigned i=0;i<count;++i) {
            auto r=encoder.encode(Recipe::fast_code,Input(input).subspan(i*n,n),frames[i]);
            if(!r || r.method!=Method::zstd)std::abort();
            frames[i].resize(r.bytes);
        }
        for(unsigned w:{1,20}) {
            std::barrier sync(w+1);
            std::atomic<unsigned> next;
            std::vector<std::jthread> pool;
            for(unsigned j=0;j<w;++j)pool.emplace_back([&]{
                Engine decoder;
                for(unsigned t=0;t<2*(trials+1);++t) {
                    sync.arrive_and_wait();
                    for(unsigned i;(i=next.fetch_add(1,std::memory_order_relaxed))<count;) {
                        auto d=decoder.decode(frames[i],Output(decoded).subspan(i*n,n));
                        if(!d || d.bytes!=n)std::abort();
                    }
                    sync.arrive_and_wait();
                }
            });
            for(unsigned t=0;t<=trials;++t)for(unsigned k=0;k<2;++k) {
                candidate=(t+k)%2;
                next=0;
                const auto start=std::chrono::steady_clock::now();
                sync.arrive_and_wait();
                sync.arrive_and_wait();
                const auto ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
                if(decoded!=input)std::abort();
                if(t)std::printf("%u,%u,%u,%d,%.4f\n",pattern,w,t,int(candidate),ms);
            }
        }
    }
}
