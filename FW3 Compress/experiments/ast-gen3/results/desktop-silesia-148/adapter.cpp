#include <cstddef>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <memory>
#include <stdexcept>
struct codec_options_t{int level,additional_param;char* work_mem;int threads;};
#define EXPORT __declspec(dllexport)
#if GEN==1
#include "codec.hpp"
struct Both{ Encoder encoder;Decoder decoder; };
#else
#include "duo_win.hpp"
#include <filesystem>
static std::filesystem::path sibling(const wchar_t* name){
    wchar_t path[32768];auto size=GetModuleFileNameW(nullptr,path,32768);
    ast3::need(size && size<32768);
    return std::filesystem::path(path).replace_filename(name);
}
static auto path3(){return sibling(L"Gen3.dll");}
static auto path2(){return sibling(L"Gen2.dll");}
#if GEN==3
#include "route-run.hpp"
using namespace ast3;
struct Both{
    static bool multi(){
        DWORD_PTR mask=0,system=0;
        need(GetProcessAffinityMask(GetCurrentProcess(),&mask,&system) && mask);
        return (mask & (mask-1))!=0;
    }
    RouteApi api{path3().c_str(),true,multi()};
    RouteApi reader{path3().c_str(),false,false};
    Engine<RouteBase> enc{api},dec{reader};
    std::unique_ptr<B[]> scratch;
};
#else
using namespace ast3;
struct Both{
    Api api{path2().c_str()};
    DuoBase engine{api};
    std::unique_ptr<B[]> scratch;
};
#endif
#endif
EXPORT char* ai(size_t,size_t,size_t){
    try{return reinterpret_cast<char*>(new Both);}
    catch(...){std::fputs("context failure\n",stderr);return nullptr;}
}
EXPORT void af(char* p){delete reinterpret_cast<Both*>(p);}
EXPORT int64_t ac(char* in,size_t n,char* out,size_t cap,codec_options_t* opt){
    try{
        if(!opt || !opt->work_mem || n>(4u<<20) || cap<8)throw std::runtime_error("encode bounds");
        auto& ctx=*reinterpret_cast<Both*>(opt->work_mem);
#if GEN==1
        auto [z,digest]=ctx.encoder({(Byte*)in,n},0,{(Byte*)out+8,cap-8});
        std::memcpy(out,&digest,8);
        return z+8;
#else
        constexpr size_t space=room+20;
        if(cap<space && !ctx.scratch)ctx.scratch=std::make_unique_for_overwrite<B[]>(space);
        B* dst=cap<space?ctx.scratch.get():(B*)out;
        View raw{(B*)in,n};Out wire{dst,space};
        size_t skip=0;
#if GEN==2
        size_t z=ctx.engine.pack(raw,wire);
#else

        auto plan=probe(raw);
        size_t z=ctx.enc.encode(raw,wire,plan,true,&skip);
#endif
        need(z && z<=cap && z+skip<=space);
        if(dst+skip!=(B*)out)std::memmove(out,dst+skip,z);
        return z;
#endif
    }catch(...){std::fprintf(stderr,"encode failure n=%zu cap=%zu\n",n,cap);return 0;}
}
EXPORT int64_t ad(char* in,size_t n,char* out,size_t cap,codec_options_t* opt){
    try{
        if(!opt || !opt->work_mem || n<=8 || cap>(4u<<20))throw std::runtime_error("decode bounds");
        auto& ctx=*reinterpret_cast<Both*>(opt->work_mem);
#if GEN==1
        uint64_t digest;std::memcpy(&digest,in,8);
        ctx.decoder({(Byte*)out,cap},0,{(Byte*)in+8,n-8},digest);
#elif GEN==2
        ctx.engine.unpack({(B*)in,n},{(B*)out,cap});
#else
        ctx.dec.decode({(B*)in,n},{(B*)out,cap});
#endif
        return cap;
    }catch(...){std::fprintf(stderr,"decode failure n=%zu cap=%zu\n",n,cap);return 0;}
}
