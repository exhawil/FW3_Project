// Compare the shipping C ABI with the retained 1989 policy 18 engine.
#include "sequence-driver.hpp"
int wmain(int argc,wchar_t** argv)try{
    check(argc==4);
    Adapter a(argv[2]);Context ref(a);
    auto set=[&](const char* k,unsigned v){auto f=(void(*)(unsigned))GetProcAddress(a.lib,k);check(f);f(v);};
    set("setDuo",4);set("setDuoKernel",4);set("setLiteral",5);set("setCluster",18);
    auto lib=LoadLibraryW(argv[3]);check(lib);
    auto init=(char*(*)())GetProcAddress(lib,"AstCreate");
    auto release=(void(*)(char*))GetProcAddress(lib,"AstDestroy");
    using Fn=size_t(*)(char*,const char*,size_t,char*,size_t);
    auto enc=(Fn)GetProcAddress(lib,"AstPack"),dec=(Fn)GetProcAddress(lib,"AstUnpack");
    check(init && release && enc && dec);
    auto ctx=init();check(ctx);
    Bytes x(capacity),y(capacity),out(block);
    puts("set,frame,raw,packed,tag");
    visitFrames(argv[1],[&](const char* name,unsigned i,char* raw,size_t n){
        auto z=ref.pack(raw,n,x.data());
        auto len=enc(ctx,raw,n,y.data(),capacity);
        check(len==z && !std::memcmp(x.data(),y.data(),len));
        check(dec(ctx,x.data(),z,out.data(),n)==n && !std::memcmp(raw,out.data(),n));
        ref.restore(y.data(),len,raw,out.data(),n);
        x[1]^=1;
        check(!dec(ctx,x.data(),z,out.data(),n));
        x[1]^=1;
        check(!dec(ctx,x.data(),z-1,out.data(),n));
        printf("%c,%u,%zu,%zu,%u\n",name[1],i,n,z,unsigned(Byte(y[9+(Byte(y[0])==243?(n+131071)/131072:0)])));
    });
    release(ctx);FreeLibrary(lib);return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
