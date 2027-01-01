#include "sequence-driver.hpp"
#include "hprice.h"
int wmain(int argc,wchar_t** argv)try{
    check(argc==4 && SetProcessAffinityMask(GetCurrentProcess(),1));
    Adapter a(argv[2]),b(argv[3]);Context base(a),probe(b);
    auto hook=reinterpret_cast<unsigned(*)(Price*,unsigned)>(GetProcAddress(b.lib,"tracePrice"));
    check(hook!=nullptr);
    Bytes gold(capacity),encoded(capacity),out(block);
    std::vector<Price> items(2048);
    puts("set,frame,raw,packed,id,lits,cost,kind,suspect,prev,sample,peak,maxsym,valid,tree,oldest,newest,encoded,start,hist,build,emit,stop");
    visitFrames(argv[1],[&](const char* name,unsigned frame,char* p,size_t n){
        auto bytes=base.pack(p,n,gold.data());
        hook(items.data(),unsigned(items.size()));
        auto used=probe.pack(p,n,encoded.data());
        auto count=hook(nullptr,0);
        check(bytes==used && !std::memcmp(gold.data(),encoded.data(),used) && count<=items.size());
        base.restore(encoded.data(),used,p,out.data(),n);
        if(!count)items[0]={};
        for(unsigned j=0;j<std::max(1u,count);++j){
            const auto& r=items[j];
            printf("%s,%u,%zu,%zu,%d",name,frame,n,used,count?int(j):-1);
            for(auto v:{r.raw,r.packed,r.kind,r.suspect,r.prev,r.sample,r.peak,r.maxsym,r.valid,r.tree,r.oldest,r.newest,r.encoded})
                printf(",%u",v);
            for(auto v:{r.start,r.hist,r.build,r.emit,r.stop})printf(",%llu",v);
            puts("");
        }
    });
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
