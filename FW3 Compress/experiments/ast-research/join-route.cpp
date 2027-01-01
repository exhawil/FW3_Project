#include "cmd-parts.hpp"
using namespace streamlab;
int wmain(int argc,wchar_t** argv)try{
    check(argc==5 && SetProcessAffinityMask(GetCurrentProcess(),1));
    Adapter a(argv[2]),b(argv[3]),c(argv[4]);
    for(auto v:{&a,&b,&c})for(auto name:{"setDuo","setDuoKernel"}){
        auto f=Fn(GetProcAddress(v->lib,name));check(f);f(4);
    }
    Context slot(a),orbit(b),hybrid(c);
    Bytes buf(capacity),ref(capacity),out(block);
    puts("set,frame,raw,tag,selected,packed");
    visitFrames(argv[1],[&](const char* name,U i,char* p,size_t n){
        auto y=hybrid.pack(p,n,buf.data());
        auto k=9+(B(buf[0])==243?(n+131071)/131072:0);check(k<y);
        U tag=B(buf[k]);
        U use=(tag==224 || tag==225) && selectProfile({(const Byte*)p,n})==77;
        auto& reference=use?orbit:slot;
        auto x=reference.pack(p,n,ref.data());
        check(y==x && !memcmp(buf.data(),ref.data(),y));
        reference.restore(ref.data(),x,p,out.data(),n);
        hybrid.restore(buf.data(),y,p,out.data(),n);
        slot.restore(buf.data(),y,p,out.data(),n);
        buf[1]^=1;check(!c.decode(buf.data(),y,out.data(),n,&hybrid.opt));buf[1]^=1;
        check(!c.decode(buf.data(),y-1,out.data(),n,&hybrid.opt));
        printf("%c,%u,%zu,%u,%u,%zu\n",name[1],i,n,tag,use,y);
    });
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
