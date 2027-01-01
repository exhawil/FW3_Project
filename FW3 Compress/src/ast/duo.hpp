#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#ifdef small
#undef small
#endif
#include <intrin.h>
#include <atomic>

// One context per active archive worker. No DLL load in the viewer, ZIP
// engine, metadata reader, or on CPUs lacking the x86-64-v3 instructions.
namespace fw3::archive::duo {
constexpr Byte marker=132;
constexpr size_t unit=4u<<20,capacity=unit+unit/8,minimum=128u<<10;
inline bool available(){
    static const bool supported=[]{
        int r[4]{};
        __cpuid(r,0);
        if(r[0]<7)return false;
        __cpuid(r,1);
        constexpr unsigned required=(1u<<0)|(1u<<9)|(1u<<12)|(1u<<13)|(1u<<19)|(1u<<20)|
                                    (1u<<22)|(1u<<23)|(1u<<27)|(1u<<28)|(1u<<29);
        if((r[2]&required)!=required || (_xgetbv(0)&6)!=6)return false;
        __cpuidex(r,7,0);
        if((r[1]&0x128)!=0x128)return false; // BMI1, AVX2, BMI2
        __cpuid(r,0x80000000);
        if(unsigned(r[0])<0x80000001u)return false;
        __cpuid(r,0x80000001);
        return (r[2]&33)==33;
    }();
    return supported;
}
struct Module {
    using Codec=size_t(*)(char*,const Byte*,size_t,Byte*,size_t);
    char* (*create)();
    void (*destroy)(char*);
    Codec pack,unpack;
    Module(){
        if(!available())throw std::runtime_error("This AST archive requires an x86-64-v3 CPU (AVX2 and BMI2).");
        wchar_t file[32768];
        auto n=GetModuleFileNameW(nullptr,file,32768);
        require(n && n<32768);
        auto dll=fs::path(file).replace_filename(L"FW3Ast.dll");
        // Keep the shared module loaded until process exit, after all workers.
        auto h=LoadLibraryExW(dll.c_str(),nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
        if(!h)throw std::runtime_error("Cannot load FW3Ast.dll. Reinstall FW3 Compress.");
        create=reinterpret_cast<decltype(create)>(GetProcAddress(h,"AstCreate"));
        destroy=reinterpret_cast<decltype(destroy)>(GetProcAddress(h,"AstDestroy"));
        pack=reinterpret_cast<Codec>(GetProcAddress(h,"AstPack"));
        unpack=reinterpret_cast<Codec>(GetProcAddress(h,"AstUnpack"));
        if(!create || !destroy || !pack || !unpack)throw std::runtime_error("Invalid FW3Ast.dll.");
    }
};
class Worker {
    char* context=nullptr;
    std::unique_ptr<Byte[]> scratch;
    static const Module& api(){static const Module m;return m;}
    char* get(){
        if(!context && !(context=api().create()))throw std::bad_alloc();
        return context;
    }
public:
    Worker()=default;
    Worker(const Worker&)=delete;
    Worker& operator=(const Worker&)=delete;
    ~Worker(){if(context)api().destroy(context);}
    // Record 132 has a checksum of the complete packet stream followed by
    // [u32 packet bytes, packet] per 4 MiB. Zero denotes exactly one raw
    // block. The index also checks the entire uncompressed record.
    size_t encode(io::View src,io::Data dst){
        require(src.size()>=minimum && dst.size()>=9);
        auto out=dst.subspan(9);
        while(!src.empty()){
            auto n=std::min(unit,src.size());
            require(out.size()>=4);
            auto payload=out.subspan(4);
            size_t z=0;
            if(n>=minimum){
                if(payload.size()<capacity && !scratch)
                    scratch=std::make_unique_for_overwrite<Byte[]>(capacity);
                auto p=payload.size()>=capacity?payload.data():scratch.get();
                z=api().pack(get(),src.data(),n,p,capacity);
                if(!z || z>capacity)throw std::runtime_error("AST block encoding failed");
                if(z>=n)z=0;
                else if(p!=payload.data()){
                    require(z<=payload.size());
                    std::memcpy(payload.data(),p,z);
                }
            }
            if(!z){
                require(n<=payload.size());
                std::memcpy(payload.data(),src.data(),n);
            }
            const auto len=std::uint32_t(z);
            std::memcpy(out.data(),&len,sizeof(len));
            out=payload.subspan(z?z:n);
            src=src.subspan(n);
        }
        dst[0]=marker;
        const auto used=dst.size()-out.size();
        auto digest=Engine::digest(dst.subspan(9,used-9));
        std::memcpy(dst.data()+1,&digest,8);
        return used;
    }
    void decode(io::View src,io::Data dst){
        require(src.size()>=13 && dst.size()>=minimum);
        std::uint64_t check;
        std::memcpy(&check,src.data()+1,8);
        src=src.subspan(9);
        require(check==Engine::digest(src));
        while(!dst.empty()){
            auto n=std::min(unit,dst.size());
            require(src.size()>=4);
            std::uint32_t z;
            std::memcpy(&z,src.data(),4);
            src=src.subspan(4);
            if(z){
                require(n>=minimum && z<n && z<=src.size());
                require(api().unpack(get(),src.data(),z,dst.data(),n)==n);
            }else{
                require(n<=src.size());
                std::memcpy(dst.data(),src.data(),n);
            }
            src=src.subspan(z?z:n);
            dst=dst.subspan(n);
        }
        require(src.empty());
    }
};
}
