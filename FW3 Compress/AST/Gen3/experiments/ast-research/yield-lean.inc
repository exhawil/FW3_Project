// Fixed 218 research adapter. The API is synchronous, so the three
// phases never overlap on a thread. No pointer into scratch is kept
// past its phase. A worker may alternate encode and decode calls.
#ifdef LITERAL_TIMING
#define DUO_CLOCK
#endif
#include "duo-wide.hpp"
#ifdef LITERAL_FRAME
#include "literal-frame.hpp"
static thread_local bool literalBook;
#ifdef LITERAL_COMPARE
static thread_local unsigned literalChoice=LITERAL_FRAME;
extern "C" FWEXPORT void setLiteral(unsigned v){
#ifdef PLAN_BASELINE
    literalChoice=(v>=4 && v<=7) || v==11?v:LITERAL_FRAME;
#else
    literalChoice=v==0 || v==1 || v==4 || v==5?v:LITERAL_FRAME;
#endif
}
#endif
#endif
#include "wide-policy.hpp"
#include "yield-model.hpp"
#include <type_traits>
#ifdef WIDE_PHRASE
#include "phrase-scan.hpp"
struct Expansion {Byte buffer[wide::phraseSpace];};
#else
struct Expansion {Byte buffer[2*wide::limit+64];};
#endif
static_assert(std::is_trivial_v<residual::Model> && std::is_trivial_v<wide::Encoder>);
static_assert(sizeof(wide::Encoder)>=sizeof(residual::Model) && sizeof(wide::Encoder)>=sizeof(Expansion));
static_assert(alignof(wide::Encoder)>=alignof(residual::Model));
#ifdef CMD_SHARED
extern "C" Byte* commandWorkspace();
static Byte* literalWorkspace(){return commandWorkspace();}
#else
alignas(wide::Encoder) static thread_local Byte scratch[sizeof(wide::Encoder)];
static Byte* literalWorkspace(){return scratch;}
#endif
static thread_local wide::Decoder wideReader;
static thread_local bool enabled=false;
#ifdef WIDE_PHRASE
#ifdef LITERAL_FRAME
#if !defined(LITERAL_MARK) || !defined(LITERAL_PLAN) || defined(LAB_MINI)
#error Requires isolated planned literals without the historical mini reader
#endif
constexpr Byte fixedTag=246;
#elif defined(CMD_CHANNEL)
// Distinct private tags. No LAB_MINI reader in this adapter.
#ifdef LAB_MINI
#error Command channel tags conflict with the historical mini reader.
#endif
#ifdef CHANNEL_POOL
constexpr Byte fixedTag=250;
#else
constexpr Byte fixedTag=248;
#endif
#elif defined(CMD_JOINT)
constexpr Byte fixedTag=254;
#else
constexpr Byte fixedTag=238;
#endif
static_assert(CMD_LADDER==11 && CMD_TIER==10 && CMD_FOLD==3 && WIDE_FIXED==7);
#elif defined(CMD_LADDER)
constexpr Byte fixedTag=236;
static_assert(CMD_LADDER==11 && CMD_TIER==10 && CMD_FOLD==3);
#elif defined(CMD_TIER) && CMD_TIER
constexpr Byte fixedTag=234;
static_assert(CMD_TIER==10 && CMD_FOLD==3);
#elif defined(CMD_FOLD) && CMD_FOLD>1
constexpr Byte fixedTag=232;
static_assert(CMD_FOLD==3);
#elif defined(CMD_ECHO_GATE)
constexpr Byte fixedTag=230;
#elif defined(CMD_ECHO) && defined(CMD_NATIVE)
constexpr Byte fixedTag=228;
#elif defined(CMD_PEAK) && defined(CMD_NATIVE)
constexpr Byte fixedTag=226;
#elif defined(CMD_NATIVE)
constexpr Byte fixedTag=224;
#elif defined(WIDE_QUARTER)
constexpr Byte fixedTag=219;
#else
constexpr Byte fixedTag=218;
#endif
#ifdef WIDE_LAYOUT
static thread_local unsigned layout;
static thread_local Expansion separate;
#endif
extern "C" {
__declspec(thread) unsigned duoMode;
FWEXPORT void setDuo(unsigned m){enabled=m==4;}
#ifdef WIDE_LAYOUT
FWEXPORT void setDuoKernel(unsigned k){layout=k;}
Byte* wideExpansion(){
#ifndef WIDE_QUARTER
    if(layout&1)return separate.buffer;
#endif
    return (::new(static_cast<void*>(literalWorkspace())) Expansion)->buffer;
}
#else
FWEXPORT void setDuoKernel(unsigned k){(void)k;}
Byte* wideExpansion(){return (::new(static_cast<void*>(literalWorkspace())) Expansion)->buffer;}
#endif
size_t wideRead(Byte* dst,size_t* count,const Byte* p,size_t n){
#ifdef LITERAL_TIMING
    meter::Scope litTimer{8};++meter::stats[9];
#endif
#if defined(WIDE_PHRASE)
#ifdef LITERAL_FRAME
    if(!literalBook)return wide::fail;
    return wide::readPlanned(wideReader,dst,*count,p,n);
#elif defined(LITERAL_JOIN)
    return wideReader.read<5,5,0,2,2>(dst,*count,p,n);
#else
    return wideReader.read<4,5>(dst,*count,p,n);
#endif
#elif defined(WIDE_QUARTER) && defined(WIDE_LAYOUT)
    switch(layout){
#define QREAD(M,R,F,G) case M:return wideReader.read<R,F,G>(dst,*count,p,n)
        QREAD(0,4,0,1);QREAD(1,5,0,1);QREAD(2,4,2,1);QREAD(3,5,2,1);
        QREAD(4,4,0,4);QREAD(5,5,0,4);QREAD(6,4,2,4);QREAD(7,5,2,4);
#undef QREAD
        default:return wide::fail;
    }
#elif defined(WIDE_QUARTER)
    return wideReader.read<5,2,4>(dst,*count,p,n);
#elif defined(WIDE_LAYOUT)
    switch(layout>>1){
        case 1:return wideReader.read<5>(dst,*count,p,n);
        case 2:return wideReader.read<4,2>(dst,*count,p,n);
        case 3:return wideReader.read<5,2>(dst,*count,p,n);
    }
#endif
    return wideReader.read<4>(dst,*count,p,n);
}
}
namespace duo {
#ifdef WIDE_PHRASE
struct SmallBook:phrase::Book{bool ready;};
#else
struct SmallBook{Byte token[65536],header[193];bool ready;};
#endif
static thread_local SmallBook book;
struct Scope{
    Scope(){duoMode=4;book.ready=false;}
    ~Scope(){duoMode=0;}
};
}
#include "islands976.hpp"
#include "yield-compact.hpp"
extern "C" size_t wideWrite(Byte* out,size_t cap,const Byte* in,size_t n){
    return pending::stage(out,cap,in,n);
}
FWEXPORT int64_t ac(char* in,size_t n,char* out,size_t cap,codec_options_t* opt){
    if(!in || !out || n>limit)return 0;
    if(!enabled || !wide::allowed(reinterpret_cast<const Byte*>(in),n))
        return baseCompress(in,n,out,cap,opt);
    duo::Scope scope;
    auto bytes=baseCompress(in,n,out,cap,opt);
    if(bytes<10)return 0;
    auto p=reinterpret_cast<Byte*>(out);
    auto at=p[0]==243?9+targets::mapBytes(466,n):9;
    if(at>=size_t(bytes))return 0;
    if(p[at]==139)return bytes;
#ifdef RESEARCH_CLUSTER
    if(at==9 && p[0]==151 && p[at]==244)return bytes;
#endif
    if(p[at]!=175)return 0;
    auto z=pending::compact(p+at+1,bytes-at-1,WIDE_FIXED,reinterpret_cast<Context*>(opt->work_mem)->scratch.get());
    if(!z)return 0;
    bytes=at+1+z;
    if(!duo::book.ready){
#ifdef CMD_NATIVE
        p[at]=fixedTag+1;
#endif
        return bytes;
    }
#ifdef WIDE_PHRASE
    if(size_t(bytes)+duo::book.bytes()>cap)return 0;
    p[at]=fixedTag;
    return bytes+duo::book.save(p+bytes);
#else
    if(size_t(bytes)+128>cap)return 0;
    p[at]=fixedTag;
    for(unsigned i=0;i<64;++i)std::memcpy(out+bytes+2*i,duo::book.header+2+3*i,2);
    return bytes+128;
#endif
}
#ifdef FINISH_LOCAL
#include "finish-reader.hpp"
#endif
FWEXPORT int64_t ad(char* in,size_t n,char* out,size_t cap,codec_options_t* opt){
    if(n<=10 || cap>limit || !opt || !opt->work_mem || !in || !out)return 0;
    Input s{reinterpret_cast<Byte*>(in),n};
    auto mapped=(s[0]==243 || s[0]==130);
    auto at=mapped?9+targets::mapBytes(466,cap):9;
    if(at>=n)return 0;
    size_t trailer=128;
#ifdef CMD_NATIVE
    if(s[at]==fixedTag+1)trailer=0;
    else
#endif
    if(s[at]!=fixedTag)return baseRestore(in,n,out,cap,opt);
#ifdef WIDE_PHRASE
    if(trailer){
        uint64_t mask;
        std::memcpy(&mask,s.data()+n-8,8);
        trailer=136+std::popcount(mask);
    }
#endif
    if((!mapped && s[0]!=151) || n<=at+1+trailer)return 0;
    duo::Scope scope;
#ifdef WIDE_PHRASE
    if(trailer && !phrase::Book::open(wideReader,s.data()+n-trailer,unsigned(trailer)))return 0;
#ifdef LITERAL_FRAME
    literalBook=trailer!=0;
#endif
#else
    if(trailer)wideReader.open(s.data()+n-trailer);
#endif
    auto* c=reinterpret_cast<Context*>(opt->work_mem);
    Output dst{reinterpret_cast<Byte*>(out),cap};
    auto data=s.subspan(at+1,n-at-1-trailer);
    try{
        uint64_t digest;
#ifdef FINISH_LOCAL
        finish::Reader reader{false,trailer!=0};
        digest=mapped?reader.read<true>(data,dst,s.subspan(9,at-9)):
                      reader.read<false>(data,dst,{});
#else
        if(mapped){
            expect(checked(ZSTD_decompressDCtx(c->dec,out,cap,data.data(),data.size()))==cap);
            digest=targets::striped<true>(dst,dst,s.subspan(9,at-9),534);
        }else digest=mix::restoreFrame<131072>(c->dec,data,dst);
#endif
        for(unsigned i=0;i<8;++i)expect(Byte(digest>>(8*i))==s[i+1]);
        return cap;
    }catch(...){return 0;}
}
