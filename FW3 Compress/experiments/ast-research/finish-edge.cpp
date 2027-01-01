#include "sequence-driver.hpp"
struct Protected{
    char* base,*end;
    Protected(){
        base=(char*)VirtualAlloc(nullptr,capacity+8192,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE);
        check(base);end=base+capacity+4096;
        DWORD old;
        for(auto p:{base,end})check(VirtualProtect(p,4096,PAGE_NOACCESS,&old));
    }
    ~Protected(){VirtualFree(base,0,MEM_RELEASE);}
};
int wmain(int argc,wchar_t** argv)try{
    check(argc==5);
    Adapter control(argv[2]),first(argv[3]),second(argv[4]);
    for(auto a:{&control,&first,&second})for(auto name:{"setDuo","setDuoKernel"}){
        auto f=(void(*)(unsigned))GetProcAddress(a->lib,name);check(f);f(4);
    }
    Context writer(control),a(first),b(second);
    Bytes packet(capacity);
    Protected input,output;
    puts("set,frame,raw,packed,tag,reader,valid,rejected");
    visitFrames(argv[1],[&](const char* set,unsigned i,char* raw,size_t n){
        if(set[1]>'2')return;
        auto size=writer.pack(raw,n,packet.data());
        auto off=10+(Byte(packet[0])==243?(n+131071)/131072:0);
        unsigned tag=Byte(packet.at(off-1));
        check((tag==238 || tag==239) && off+12<size && Byte(packet[off+4])==0xa0);
        char* src=input.end-size;
        char* dst=output.end-n;
        std::memcpy(src,packet.data(),size);
        for(Context* c:{&a,&b}){
            unsigned failures=0;
            auto reject=[&](size_t z){
                check(!c->a.decode(src,z,dst,n,&c->opt));++failures;
            };
            auto bad=[&](size_t at,unsigned value){
                auto prior=src[at];src[at]=char(value);
                reject(size);src[at]=prior;
            };
            c->restore(src,size,raw,dst,n);
            for(size_t z=0;z<off+12;++z)reject(z);
            for(unsigned j=0;j<4;++j)bad(off+j,0);
            for(unsigned value:{0x80u,0xa1u,0xa4u,0xa8u,0xb0u,0xe0u})bad(off+4,value);
            for(unsigned j=5;j<9;++j)bad(off+j,Byte(src[off+j])^1);
            bad(off+9,Byte(src[off+9])|6); // reserved block
            bad(off+11,255); // exceeds the block limit
            bad(off+9,Byte(src[off+9])|1); // premature last block
            if(i%16==0){
                for(size_t cut:{2u,3u,7u,8u,64u,127u,136u,200u})reject(size-cut);
                reject(size/2);
            }
            c->restore(src,size,raw,dst,n);
            check(!memcmp(src,packet.data(),size));
            printf("%c,%u,%zu,%zu,%u,%d,2,%u\n",set[1],i,n,size,tag,c==&a?1781:1782,failures);
        }
    });
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
