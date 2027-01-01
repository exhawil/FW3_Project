#include "sequence-driver.hpp"
int wmain(int argc,wchar_t** argv)try{
    check(argc==4);
    Adapter a(argv[2]),b(argv[3]);
    for(auto lib:{a.lib,b.lib})for(auto name:{"setDuo","setDuoKernel"}){
        auto f=reinterpret_cast<void(*)(unsigned)>(GetProcAddress(lib,name));check(f);f(4);
    }
    auto take=(void(*)(uint64_t*))GetProcAddress(b.lib,"matchLines");check(take);
    Context ref(a),trial(b);
    Bytes gold(capacity),packet(capacity),out(block);
    uint64_t rows[48][8]{};
    puts("set,frame,raw,packed,policy,band,width,calls,compared,full,crossSrc,crossDst,extraSrc,extraDst,extraBytes");
    take(rows[0]);
    visitFrames(argv[1],[&](const char* name,unsigned i,char* p,size_t n){
        if(name[1]>'2')return;
        auto x=ref.pack(p,n,gold.data()),y=trial.pack(p,n,packet.data());
        check(x==y && !memcmp(gold.data(),packet.data(),x));
        take(rows[0]);
        ref.restore(packet.data(),x,p,out.data(),n);
        trial.restore(gold.data(),x,p,out.data(),n);
        for(unsigned j=0;j<48;++j){
            printf("%c,%u,%zu,%zu,%u,%u,%u",name[1],i,n,x,j/16,(j/4)%4,8u<<(j%4));
            for(auto v:rows[j])printf(",%llu",v);
            puts("");
        }
    });
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
