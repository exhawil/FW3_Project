#include "duo_win.hpp"
#include "resident.hpp"
#include "route-run.hpp"
#include <filesystem>
#include <cstdio>
using namespace ast3;
struct Edge {
    B* ptr; Out data;
    explicit Edge(size_t n){
        size_t m=(n+4095)&~size_t(4095);
        ptr=(B*)VirtualAlloc(nullptr,m+4096,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE);
        need(ptr);DWORD old;need(VirtualProtect(ptr+m,4096,PAGE_NOACCESS,&old)!=0);
        data={ptr+m-n,n};
    }
    ~Edge(){VirtualFree(ptr,0,MEM_RELEASE);}
};
int wmain()try{
    auto path=std::filesystem::absolute(L"FW3Ast.dll");
    RouteApi packer(path.c_str(),true,false),reader(path.c_str(),false,false);
    packer.predict=packer.word=packer.fringe=true;
    auto enc=std::make_unique<Engine<RouteBase>>(packer);
    Pool<RouteBase> decoder(1,reader);
    Edge store(header+room);
    U state=3197103;
    auto gen=[&](){state^=state<<13;state^=state>>17;state^=state<<5;return B(state);};
    int valid=0,bad=0;
    for(U n:{262144u,262145u,1048575u,4194304u})for(U count:{1u,2u,5u,16u}){
        Edge x(n),prior(n+7),y(n);
        std::generate(x.data.begin(),x.data.end(),gen);
        std::generate(prior.data.begin(),prior.data.end(),gen);
        Links b;
        for(U i=0;i<count;++i){
            U len=65536/count;
            U dst=i==count-1?n-len:i*(n/count);
            U src=i==count-1?n+7-len:i*(n/count)+37;
            b.offer<16>({1,src,dst,len},n);
            std::memcpy(x.data.data()+dst,prior.data.data()+src,len);
        }
        need(b.count==count);
        auto z=enc->link(x.data,store.data,b,{},true);
        Edge wire(z);
        auto reset=[&](){std::memcpy(wire.data.data(),store.data.data(),z);};
        reset();
        auto kind=count==1?Past:PastMany;
        need(wire.data[11]==kind);
        auto decode=[&](View packet,View prev){
            Job j;j.encoded=packet;j.restored=y.data;j.prior=prev;j.length=packet.size();
            decoder.run(std::span<Job>(&j,1),Islands,false);
        };
        auto check=[&](){
            std::memset(y.data.data(),0,n);
            decode(wire.data,prior.data);
            need(!std::memcmp(y.data.data(),x.data.data(),n));++valid;
        };
        auto reject=[&](View packet,View prev){
            try{decode(packet,prev);}catch(const std::exception&){++bad;return;}
            need(false);
        };
        check();
        reject(wire.data,{});
        reject(wire.data,prior.data.first(n+6));
        prior.data.back()^=1;reject(wire.data,prior.data);prior.data.back()^=1;
        for(auto len:{size_t(0),size_t(header-1),size_t(header),z-1})reject(wire.data.first(len),prior.data);
        wire.data.back()^=1;reject(wire.data,prior.data);reset();
        auto corrupt=[&](size_t at,U value){
            put(wire.data.last(b.trailer()).data()+at,value);
            seal(wire.data,kind,n,z-header);
            reject(wire.data,prior.data);reset();
        };
        corrupt(0,load(wire.data.last(b.trailer()).data())^1);
        corrupt(8,0);corrupt(8,2);corrupt(12,0xffffffffu);corrupt(12,n+7);
        corrupt(16,0xffffffffu);corrupt(20,0xffffffffu);corrupt(20,0);
        if(count>1){corrupt(b.trailer()-4,1);corrupt(b.trailer()-4,17);corrupt(32,0);}
        check();
    }
    puts("valid,rejected");std::printf("%d,%d\n",valid,bad);
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
