#pragma once
#include "plan.hpp"
#include <windows.h>
#include <psapi.h>
#include <intrin.h>
namespace ast3 {
struct Api {
    using Fn=size_t(*)(char*,const B*,size_t,B*,size_t);
    HMODULE mod=nullptr;
    char* (*init)()=nullptr;
    void (*destroy)(char*)=nullptr;
    Fn pack=nullptr,unpack=nullptr;
    explicit Api(const wchar_t* file){
        if(!file)return;
        int a[4];
        __cpuid(a,1);
        need((a[2]&(1<<27)) && (_xgetbv(0)&6)==6);
        __cpuidex(a,7,0);need((a[1]&0x128)==0x128);
        mod=LoadLibraryExW(file,nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
        need(mod);
        init=(decltype(init))GetProcAddress(mod,"AstCreate");
        destroy=(decltype(destroy))GetProcAddress(mod,"AstDestroy");
        pack=(Fn)GetProcAddress(mod,"AstPack");
        unpack=(Fn)GetProcAddress(mod,"AstUnpack");
        if(!init || !destroy || !pack || !unpack){FreeLibrary(mod);need(false);}
    }
    ~Api(){if(mod)FreeLibrary(mod);}
    Api(const Api&)=delete;
};
struct DuoBase {
    Api& api;
    char* ctx;
    explicit DuoBase(Api& a):api(a),ctx(a.mod?a.init():nullptr){need(!a.mod || ctx);}
    DuoBase(const DuoBase&)=delete;
    ~DuoBase(){if(ctx)api.destroy(ctx);}
    size_t pack(View x,Out y){
        need(ctx);
        size_t n=api.pack(ctx,x.data(),x.size(),y.data(),y.size());
        need(n>10 && n<=y.size());return n;
    }
    void unpack(View x,Out y){
        need(ctx && api.unpack(ctx,x.data(),x.size(),y.data(),y.size())==y.size());
    }
};
}
