#include "sequence-driver.hpp"
int wmain(int argc,wchar_t** argv)try{
    check(argc==4); Adapter original(argv[2]),gate(argv[3]);
    Context ref(original),test(gate);
    using Fn=void(*)(unsigned);
    auto set=[&](const char* key,unsigned value){auto f=Fn(GetProcAddress(original.lib,key));check(f);f(value);};
    set("setDuo",4);set("setDuoKernel",4);set("setCluster",18);set("setLiteral",5);
    Bytes packet(capacity),baseline(capacity),out(block);
    puts("set,frame,raw,packed,tag");
    visitFrames(argv[1],[&](const char* group,unsigned i,char* raw,size_t n){
        auto z=ref.pack(raw,n,baseline.data());
        set("setDuo",0);set("setCluster",0);set("setLiteral",0);
        auto y=test.pack(raw,n,packet.data());
        check(z==y && !std::memcmp(packet.data(),baseline.data(),y));
        test.restore(packet.data(),y,raw,out.data(),n);
        auto at=9+(Byte(packet[0])==243?(n+131071)/131072:0);
        check(at<y);printf("%c,%u,%zu,%zu,%u\n",group[1],i,n,y,unsigned(Byte(packet[at])));
    });
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
