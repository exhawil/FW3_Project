#include "sequence-driver.hpp"
int wmain(int argc,wchar_t** argv)try{
    check(argc==4);
    Adapter a(argv[2]),b(argv[3]);Context base(a),probe(b);
    auto count=reinterpret_cast<void(*)(uint64_t*)>(GetProcAddress(b.lib,"readPath"));check(count!=nullptr);
    Bytes gold(capacity),encoded(capacity),out(block);
    puts("set,frame,raw,packed,tag,method,plain,plainBlocks,plainMatches,normalized,normBlocks,normMatches,stock");
    visitFrames(argv[1],[&](const char* name,unsigned frame,char* p,size_t n){
        auto bytes=base.pack(p,n,gold.data());
        uint64_t values[7];count(values);
        auto got=probe.pack(p,n,encoded.data());count(values);
        check(bytes==got && !std::memcmp(gold.data(),encoded.data(),got));
        base.restore(encoded.data(),got,p,out.data(),n);
        unsigned tag=Byte(gold[0]);size_t at=9+(tag==243?(n+131071)/131072:0);
        check(at<got);
        printf("%s,%u,%zu,%zu,%u,%u",name,frame,n,got,tag,Byte(gold[at]));
        for(auto v:values)printf(",%llu",v);
        puts("");
    });
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
