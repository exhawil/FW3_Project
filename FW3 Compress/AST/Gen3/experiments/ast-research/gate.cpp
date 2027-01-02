// Research adapters for the original four-function lzbench DLL interface.
#define FWEXPORT __declspec(dllexport)
#include "codecs.h"
#define ZSTD_STATIC_LINKING_ONLY
#include <zstd.h>
#include <span>
#include <new>
#ifdef FUSED_GATE
#include <atomic>
// lzbench creates one work context per external worker before measuring.
// codec_options_t::threads only counts codec-internal workers.
static std::atomic<unsigned> contexts{0};
#endif
using Byte=unsigned char;
using Input=std::span<const Byte>;
using Output=std::span<Byte>;
static size_t checked(size_t n){
    if(ZSTD_isError(n))throw n;
    return n;
}
#include "routing.hpp"
#ifdef SEALED_GATE
#include <algorithm>
#include <vector>
#include <cstring>
#include <bit>
#include <stdexcept>
#include <immintrin.h>
constexpr size_t limit=4u<<20;
static void expect(bool ok){if(!ok)throw std::runtime_error("invalid block");}
#include "islands.hpp"
#ifdef LITERAL_TIMING
#include "literal-timing.hpp"
#endif
#ifdef LAB_PHASE
#include <chrono>
static thread_local unsigned long long elapsed[10];
extern "C" unsigned long long labClock(){
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}
extern "C" void labSpan(unsigned i,unsigned long long start){
    elapsed[i]+=labClock()-start;
}
extern "C" FWEXPORT void readPhase(unsigned long long* out){
    std::memcpy(out,elapsed,sizeof(elapsed));
    std::memset(elapsed,0,sizeof(elapsed));
}
#define MEASURE_STEP(i,action) do{auto start=labClock();action;labSpan(i,start);}while(false)
#endif
#include "mix.hpp"
#if SHORT_PARSER == 548 || SHORT_PARSER == 573
#define FILTERED_GATE
#include <memory>
#include <array>
#include "relocate.hpp"
#include "targets.hpp"
#include "filtered.hpp"
#endif
#endif
struct Context{
#ifdef FILTERED_GATE
    std::unique_ptr<Byte[]> scratch{new(std::nothrow) Byte[limit]};
#endif
#ifdef SEALED_GATE
    std::vector<uint32_t> table;
#endif
    ZSTD_CCtx* enc=ZSTD_createCCtx();
    ZSTD_DCtx* dec=ZSTD_createDCtx();
    ~Context(){ZSTD_freeCCtx(enc);ZSTD_freeDCtx(dec);}
};
FWEXPORT char* ai(size_t,size_t,size_t){
    auto* ctx=new(std::nothrow) Context;
    if(!ctx || !ctx->enc || !ctx->dec){delete ctx;return nullptr;}
#ifdef FILTERED_GATE
    if(!ctx->scratch){delete ctx;return nullptr;}
#endif
#ifdef FUSED_GATE
    contexts.fetch_add(1,std::memory_order_relaxed);
#endif
    return reinterpret_cast<char*>(ctx);
}
FWEXPORT void af(char* p){
#ifdef FUSED_GATE
    if(p)contexts.fetch_sub(1,std::memory_order_relaxed);
#endif
    delete reinterpret_cast<Context*>(p);
}
FWEXPORT int64_t ac(char* in,size_t n,char* out,size_t cap,codec_options_t* opt){
    if(!cap || !opt || !opt->work_mem)return 0;
    auto* c=reinterpret_cast<Context*>(opt->work_mem);
    try{
#ifdef FUSED_GATE
#ifdef SHORT_PARSER
        constexpr unsigned parser=SHORT_PARSER;
#elif defined(TAGGED_GATE)
        constexpr unsigned parser=278;
#elif defined(FRACTION_GATE)
        constexpr unsigned parser=269;
#else
        constexpr unsigned parser=195;
#endif
#ifdef FILTERED_GATE
#ifdef LAB_MINI
        islands::recordBuffer=c->scratch.get();
#endif
        return filtered::pack(parser,c->enc,c->table,{c->scratch.get(),limit},
                              {(Byte*)in,n},{(Byte*)out,cap},contexts.load(std::memory_order_relaxed)>1);
#else
        return mix::seal(c->enc,c->table,{(Byte*)in,n},{(Byte*)out,cap},parser,214,
                         contexts.load(std::memory_order_relaxed)>1);
#endif
#elif defined(SEALED_GATE)
        return mix::seal(c->enc,c->table,{(Byte*)in,n},{(Byte*)out,cap});
#else
        return packProfile(c->enc,{(Byte*)in,n},{(Byte*)out,cap});
#endif
    }
    catch(...){return 0;}
}
FWEXPORT int64_t ad(char* in,size_t n,char* out,size_t cap,codec_options_t* opt){
    if(n<=1 || !opt || !opt->work_mem)return 0;
    auto* c=reinterpret_cast<Context*>(opt->work_mem);
#ifdef SEALED_GATE
    try{
        Input s{(Byte*)in,n};Output dst{(Byte*)out,cap};
#ifdef FILTERED_GATE
        if((s[0]==243 || s[0]==130)){
            filtered::unpack(SHORT_PARSER,c->dec,{c->scratch.get(),limit},s,dst);
            return cap;
        }
#endif
#ifdef FUSED_GATE
#ifdef LAB_MINI
        if(n>=13 && s[0]==151 && s[9]>=241 && s[9]<=252){
            if(!islands::get(s.data()+10))return 0;
            switch(s[9]){
#define MINI_READ(i) case 240+i:flat::restoreGaps<i>(s,dst);return cap
                MINI_READ(1);MINI_READ(2);MINI_READ(3);MINI_READ(4);MINI_READ(5);MINI_READ(6);
                MINI_READ(7);MINI_READ(8);MINI_READ(9);MINI_READ(10);MINI_READ(11);MINI_READ(12);
#undef MINI_READ
            }
        }
#endif
#ifdef RESEARCH_CLUSTER
#ifdef SEPARATE_SPARSE
        if(n>=13 && s[0]==151 && (s[9]==244 || s[9]==139)){
            sparse_kernel::restore(s,dst);
            return cap;
        }
#else
        if(n>=13 && s[0]==151 && s[9]==244){
            if(!islands::get(s.data()+10))return 0;
#ifdef RESEARCH_GAP_FIXED
            flat::restoreGaps<4,2048>(s,dst);
#elif defined(RESEARCH_GAP_MOVE)
            flat::moveRestore(s,dst);
#else
            flat::restoreGaps<4>(s,dst);
#endif
            return cap;
        }
#endif
#endif
#ifndef SEPARATE_SPARSE
        if(n>=13 && s[0]==151 && s[9]==139){
            if(islands::get(s.data()+10))flat::restoreGaps(s,dst);
            else flat::open(s,dst,214);
            return cap;
        }
#endif
#endif
#ifdef STREAM_GATE
        mix::open(c->dec,s,dst,232);
#else
        mix::open(c->dec,s,dst);
#endif
        return cap;
    }
    catch(...){return 0;}
#else
    if(in[0]!=1 && in[0]!=42 && in[0]!=74 && in[0]!=77)return 0;
    auto size=ZSTD_decompressDCtx(c->dec,out,cap,in+1,n-1);
    return ZSTD_isError(size)?0:int64_t(size);
#endif
}
