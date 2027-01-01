#include "sequence-driver.hpp"
using U=uint32_t;
int wmain(int argc,wchar_t** argv)try{
    check(argc==4 && SetProcessAffinityMask(GetCurrentProcess(),1));
    Adapter a(argv[2]),b(argv[3]);
    for(auto lib:{a.lib,b.lib})for(auto name:{"setDuo","setDuoKernel"}){
        auto f=reinterpret_cast<void(*)(unsigned)>(GetProcAddress(lib,name));check(f);f(4);
    }
    auto take=(void(*)(uint64_t*))GetProcAddress(b.lib,"missTake");
    check(take);
    Context ref(a),trial(b);
    Bytes control(capacity),packet(capacity),out(block);
    puts("set,frame,raw,packed,policy,band,probes,repeat,left,right,miss,plain,alias,back,consumed,fromLeft,fromRight,recovered,hitOrigin,fillOrigin,unknown,streak");
#ifdef SCOUT_TEXT
    constexpr U count=36;
#else
    constexpr U count=24;
#endif
    uint64_t rows[count][16]{};
    take(rows[0]);
    visitFrames(argv[1],[&](const char* name,U i,char* p,size_t n){
        if(name[1]>'2')return;
        auto x=ref.pack(p,n,control.data()),y=trial.pack(p,n,packet.data());
        check(x==y && !memcmp(packet.data(),control.data(),x));
        take(rows[0]);
        ref.restore(packet.data(),y,p,out.data(),n);
        trial.restore(control.data(),x,p,out.data(),n);
        for(U j=0;j<count;++j){
            printf("%c,%u,%zu,%zu,%u,%u",name[1],i,n,x,j/12,j%12);
            for(auto value:rows[j])printf(",%llu",value);
            puts("");
        }
    });
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
