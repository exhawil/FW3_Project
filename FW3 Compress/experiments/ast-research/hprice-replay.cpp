#include "sequence-driver.hpp"
#include <chrono>
#include "common/huf.h"
extern "C" size_t priceCount(unsigned,unsigned*,unsigned*,const void*,size_t);
extern "C" size_t priceWrite(unsigned,void*,size_t,const void*,size_t,const HUF_CElt*,int);
using Capture=void(*)(unsigned,const void*,size_t,const void*,int);
using Time=std::chrono::steady_clock;
using Us=std::chrono::duration<double,std::micro>;
struct InputBlock {
    std::vector<Byte> data;
    int flags;
    HUF_CElt t[HUF_CTABLE_SIZE_ST(255)];
};
static std::vector<InputBlock> groups[2];
static void keep(unsigned op,const void* p,size_t n,const void* table,int flags){
    auto& x=groups[op].emplace_back();
    x.flags=flags;
    x.data.assign(static_cast<const Byte*>(p),static_cast<const Byte*>(p)+n);
    if(op)std::memcpy(x.t,table,sizeof x.t);
}
int wmain(int argc,wchar_t** argv)try{
    check(argc==4 && SetProcessAffinityMask(GetCurrentProcess(),1));
    Adapter a(argv[2]),b(argv[3]);Context old(a),lab(b);
    auto set=reinterpret_cast<void(*)(Capture)>(GetProcAddress(b.lib,"setObserver"));
    auto count=reinterpret_cast<size_t(*)(unsigned*,unsigned*,const void*,size_t,void*,size_t)>(GetProcAddress(b.lib,"standardCount"));
    auto write=reinterpret_cast<size_t(*)(void*,size_t,const void*,size_t,const void*,int)>(GetProcAddress(b.lib,"standardWrite"));
    check(set && count && write);
    Bytes packed(capacity),out(block),encoded(210000),gold(210000);
    alignas(64) unsigned work[1024],freq[256],expected[256];
    puts("set,frame,packed,op,bucket,blocks,lits,trial,mode,us");
    visitFrames(argv[1],[&](const char* name,unsigned frame,char* p,size_t n){
        if(name[1]=='4')return;
        groups[0].clear();groups[1].clear();set(keep);
        auto bytes=lab.pack(p,n,packed.data());set(nullptr);
        old.restore(packed.data(),bytes,p,out.data(),n);
        for(unsigned op=0;op<2;++op){
            struct Bucket{double us[8][7]{};size_t bytes=0,items=0;};
            Bucket bins[4];
            for(auto& x:groups[op]){
                auto raw=x.data.data();auto len=x.data.size();
                check(len && len<=131072);
                unsigned high=255;
                auto size=op?write(gold.data(),gold.size(),raw,len,x.t,x.flags)
                    :count(expected,&high,raw,len,work,sizeof(work));
                check(size && size<=gold.size());
                unsigned bucket=len<1024?0:len<8192?1:len<32768?2:3;
                auto& bin=bins[bucket];auto id=bin.items++;bin.bytes+=len;
                for(unsigned t=0;t<(frame%4==0?8u:1u);++t)for(unsigned j=0;j<7;++j){
                    unsigned m=unsigned((id+frame+3*t+j)%7);
                    unsigned max=255;
                    auto start=Time::now();
                    size_t got;
                    if(op)got=m?priceWrite(m,encoded.data(),encoded.size(),raw,len,x.t,x.flags):
                                write(encoded.data(),encoded.size(),raw,len,x.t,x.flags);
                    else got=m?priceCount(m,freq,&max,raw,len):count(freq,&max,raw,len,work,sizeof(work));
                    auto stop=Time::now();
                    if(size!=got || (op?std::memcmp(encoded.data(),gold.data(),size)!=0:
                          max!=high || std::memcmp(expected,freq,sizeof freq)!=0)){
                        std::fprintf(stderr,"%s %u op %u m %u n %zu log %u size %zu got %zu\n",name,frame,op,m,len,unsigned(x.t[0])&255,size,got);
                        check(false);
                    }
                    bin.us[t][m]+=Us(stop-start).count();
                }
            }
            for(unsigned k=0;k<4;++k){
                auto& bin=bins[k];if(!bin.items)continue;
                for(int t=-1;t<(frame%4==0?7:0);++t)for(unsigned m=0;m<7;++m)
                    printf("%s,%u,%zu,%u,%u,%zu,%zu,%d,%u,%.3f\n",name,frame,bytes,op,k,bin.items,bin.bytes,t,m,bin.us[t+1][m]);
            }
        }
    });
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
