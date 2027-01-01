// The frozen lzbench binary imports the 948 ABI from fw.dll.
// Use the exact archived engine, including its own per-thread configuration.
#define FWEXPORT __declspec(dllexport)
#include "adapter.hpp"
using Fn=void(*)(unsigned);
static fs::path sibling(){
    HMODULE module=nullptr;
    check(GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
        GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,reinterpret_cast<LPCWSTR>(&ai),&module));
    wchar_t name[32768];
    DWORD n=GetModuleFileNameW(module,name,32768);check(n && n<32768);
    return fs::path(name).parent_path()/L"duo1989.dll";
}
struct Engine {
    Adapter api{sibling()};
    Fn duo,kernel,literal,cluster;
    Fn get(const char* key){
        auto fn=Fn(GetProcAddress(api.lib,key));check(fn);return fn;
    }
    Engine():duo(get("setDuo")),kernel(get("setDuoKernel")),
             literal(get("setLiteral")),cluster(get("setCluster")){}
    void select()const{
        duo(4);kernel(4);literal(5);cluster(18);
    }
};
// Own the module for the benchmark process lifetime. Do not load or free
// a DLL from DllMain or a CRT detach callback.
static Engine* engine(){
    static Engine* const api=new Engine;
    return api;
}
FWEXPORT char* ai(size_t n,size_t a,size_t b){
    try{return engine()->api.init(n,a,b);}catch(...){return nullptr;}
}
FWEXPORT void af(char* mem){if(mem)engine()->api.release(mem);}
FWEXPORT int64_t ac(char* p,size_t n,char* out,size_t cap,codec_options_t* opt){
    auto e=engine();e->select();return e->api.encode(p,n,out,cap,opt);
}
FWEXPORT int64_t ad(char* p,size_t n,char* out,size_t cap,codec_options_t* opt){
    auto e=engine();e->select();return e->api.decode(p,n,out,cap,opt);
}
