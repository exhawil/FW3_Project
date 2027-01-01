#include "duo_win.hpp"
#include "split.hpp"
#include <random>
#include <cstdio>
using namespace ast3;
struct Guard {
    B* raw;
    size_t size;
    explicit Guard(size_t n):size((n+4095)&~size_t(4095)){
        raw=(B*)VirtualAlloc(nullptr,size+8192,MEM_RESERVE,PAGE_NOACCESS);
        need(raw && VirtualAlloc(raw+4096,size,MEM_COMMIT,PAGE_READWRITE));
    }
    ~Guard(){VirtualFree(raw,0,MEM_RELEASE);}
    Out end(size_t n){need(n<=size);return {raw+4096+size-n,n};}
};
size_t iteration=0,stage=0,idx=0;
int main()try{
    std::mt19937_64 gen(153);
    Guard input(frame),output(frame),enc(header+room),dec(header+room);
    std::vector<U> table;
    size_t damaged=0,bad=0,split=0,directs=0,walked=0;
    for(size_t i=0;i<320;++i){
        iteration=i;stage=1;size_t n=(i%4==0)?131072+i/4:(i%4==1)?frame-i/4:131072+(gen()%(frame-131072));
        auto x=input.end(n),y=output.end(n),wire=enc.end(header+room);
        for(size_t j=0;j<n;j+=8){uint64_t value=gen();std::memcpy(x.data()+j,&value,std::min<size_t>(n-j,8));}
        if(i%7){
            size_t pos=4096+(gen()%4096);
            size_t step=16+(gen()%8192);
            for(;pos+step+512<n;pos+=step+512){
                auto len=12+(gen()%500),from=gen()%(pos-len);
                std::memcpy(x.data()+pos,x.data()+from,len);
            }
            std::memcpy(x.data()+n-8192,x.data(),8192);
            if(i%7==2)std::memset(x.data()+n/2,0,n/4);
            if(i%7==3)for(size_t j=8;j<n/2;++j)x[j]=x[j%7];
        }
        stage=2;auto z=sparse::splitFrame(x,wire,table,i%2);
        stage=3;auto packet=dec.end(z);
        std::memcpy(packet.data(),wire.data(),z);
        if(packet[11]==Direct){
            ++directs;
            auto r=ast3::read(packet);
            need((key(packet.data()+12)^hash(packet.first(12)))==materialize(r.body,y));
        }else{
            ++split;
            sparse::restoreSplit(packet,y);
        }
        stage=4;need(!std::memcmp(x.data(),y.data(),n));
        if(packet[11]!=sparse::Split)continue;
        auto reject=[&](View v){
            bool failed=false;
            try{sparse::restoreSplit(v,y);}catch(const std::runtime_error&){failed=true;}
            need(failed);
        };
        stage=5;for(size_t cut:{size_t(0),size_t(19),size_t(20),z/2,z-1}){reject(packet.first(cut));++bad;}
        auto cmds=sparse::islands::get(packet.last(11).data());
        for(size_t k=0;k<27;++k){
            stage=6;idx=k;size_t j=k<20?k:k<24?z-1-(k-20):k==24?z-11-cmds:k==25?z-12:20+gen()%(z-20);
            B mask=B(1u<<(gen()%8));packet[j]^=mask;
            reject(packet);++damaged;packet[j]^=mask;
        }
        // Valid table checksum with an invalid first repeat, or a reference
        // before the beginning of history. These must fail the parser.
        auto p=packet.data()+z-12;
        for(int kind=0;kind<2;++kind){
            stage=7;idx=kind;*p=kind?1:0;
            if(kind && cmds>=4){p[-1]=p[-2]=p[-3]=0;}
            put(packet.data()+12,sparse::check(packet,cmds));
            reject(packet);++walked;
        }
    }
    stage=8;idx=split;need(split>=200 && directs>=32);
    std::printf("PASS split=%zu direct=%zu mutations=%zu truncated=%zu invalid_records=%zu\n",split,directs,damaged,bad,walked);
    return 0;
}catch(...){std::printf("FAIL %zu %zu %zu\n",iteration,stage,idx);return 1;}
