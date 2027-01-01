#include "sequence-driver.hpp"
using U=unsigned;
int wmain(int argc,wchar_t** argv)try{
    check(argc==4);Adapter old(argv[2]),fresh(argv[3]);Context a(old),b(fresh);
    for(auto lib:{old.lib,fresh.lib})for(auto name:{"setDuo","setDuoKernel"}){
        auto f=reinterpret_cast<void(*)(unsigned)>(GetProcAddress(lib,name));check(f);f(4);
    }
    Bytes orig(capacity),next(capacity),out(block);
    puts("set,frame,raw,base,tag,trial,newtag,trailer,probes");
    visitFrames(argv[1],[&](const char* name,U i,char* p,size_t n){
        auto x=a.pack(p,n,orig.data()),y=b.pack(p,n,next.data());
        a.restore(orig.data(),x,p,out.data(),n);b.restore(next.data(),y,p,out.data(),n);
        auto at=9+(Byte(orig[0])==243?(n+131071)/131072:0);
        check(x>at && y>at && !memcmp(orig.data(),next.data(),at));
        U tag=Byte(orig[at]),id=Byte(next[at]),trailer=0,probes=0;
        if(tag==236 || tag==237){
            check(id==tag+2);
            auto reject=[&](size_t z){check(!fresh.decode(next.data(),z,out.data(),n,&b.opt));++probes;};
            check(!old.decode(next.data(),y,out.data(),n,&a.opt));
            check(!fresh.decode(orig.data(),x,out.data(),n,&b.opt));probes+=2;
            next[1]^=1;reject(y);next[1]^=1;
            reject(y-1);
            if(tag==236){
                uint64_t mask;check(y>=136);memcpy(&mask,next.data()+y-8,8);
                trailer=136+std::popcount(mask);check(y>at+1+trailer);
                next[y-1]^=char(128);reject(y);next[y-1]^=char(128);
                reject(y-trailer);
            }else check(x==y && !memcmp(orig.data()+at+1,next.data()+at+1,x-at-1));
            b.restore(next.data(),y,p,out.data(),n);
        }else check(x==y && !memcmp(orig.data(),next.data(),x));
        printf("%c,%u,%zu,%zu,%u,%zu,%u,%u,%u\n",name[1],i,n,x,tag,y,id,trailer,probes);
    });
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
