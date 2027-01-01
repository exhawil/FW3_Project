#include "sequence-driver.hpp"
using U=unsigned;
int wmain(int argc,wchar_t** argv)try{
    check(argc==4);Adapter old(argv[2]),fresh(argv[3]);Context a(old),b(fresh);
    for(auto lib:{old.lib,fresh.lib})for(auto name:{"setDuo","setDuoKernel"}){
        auto f=reinterpret_cast<void(*)(unsigned)>(GetProcAddress(lib,name));check(f);f(4);
    }
    Bytes orig(capacity),next(capacity),out(block);
#ifdef PIN_FIXED
    auto set=reinterpret_cast<void(*)(unsigned)>(GetProcAddress(old.lib,"setRoute"));
    check(set);set(5);
#endif
#ifdef PIN_DUAL
    auto lane=reinterpret_cast<unsigned(*)(unsigned)>(GetProcAddress(fresh.lib,"selectLane"));
    check(lane && lane(PIN_DUAL)==(PIN_DUAL?187u:139u));
#endif
    puts("set,frame,raw,packed,tag,identical,probes");
    visitFrames(argv[1],[&](const char* name,U i,char* p,size_t n){
        auto x=a.pack(p,n,orig.data()),y=b.pack(p,n,next.data());
        check(x==y && !memcmp(orig.data(),next.data(),x));
        a.restore(next.data(),y,p,out.data(),n);b.restore(orig.data(),x,p,out.data(),n);
        auto at=9+(Byte(orig[0])==243?(n+131071)/131072:0);
        check(x>at);U tag=Byte(orig[at]),probes=0;
        if(tag==238 || tag==239 || tag==254 || tag==255){
            auto reject=[&](size_t z){check(!fresh.decode(next.data(),z,out.data(),n,&b.opt));++probes;};
            next[1]^=1;reject(y);next[1]^=1;
            reject(y-1);
            if(tag==238 || tag==254){
                uint64_t mask;check(y>=136);memcpy(&mask,next.data()+y-8,8);
                size_t trailer=136+std::popcount(mask);check(y>at+1+trailer);
                next[y-1]^=char(128);reject(y);next[y-1]^=char(128);
                reject(y-trailer);
            }
            b.restore(next.data(),y,p,out.data(),n);
        }
        printf("%c,%u,%zu,%zu,%u,1,%u\n",name[1],i,n,x,tag,probes);
    });
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
