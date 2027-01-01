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
    packer.predict=true;
    auto enc=std::make_unique<Engine<RouteBase>>(packer),dec=std::make_unique<Engine<RouteBase>>(reader);
    Edge store(frame+room+header),src(frame),dst(frame);
    U randval=3197103;
    auto gen=[&](){randval^=randval<<13;randval^=randval>>17;randval^=randval<<5;return randval;};
    int raw=0,second=0,fallback=0,bad=0,total=0;
    for(U n:{262143u,262144u,262145u,266240u,524288u,1048576u,4190208u,4194304u}){
        auto x=src.data.last(n),y=dst.data.last(n),wire=store.data.last(header+room);
        for(int k=0;k<8;++k){
            U v=0;
            for(size_t i=0;i<n/4;i++){
                if(k<3 || (gen()%7)==0)v=gen()&255;
                U a=v*0x10101u;
                if(k==4)a=gen()&0xffffff;
                if(k==5)a=gen()&65535;
                if(k==6)a=U(i/3)+(gen()&7);
                put(x.data()+4*i,a|(k&1?0xff000000:0));
            }
            for(size_t i=n&~size_t(3);i<n;i++)x[i]=B(gen());
            if(k==2)x[n-5]^=1;
            if(k==7)x[n/2+3]^=1;
            auto before=hash(x);
            auto size=enc->encode(x,wire,{},false);need(size<=wire.size());
            Edge exact(size);auto w=exact.data;
            std::memcpy(w.data(),wire.data(),size);
            std::memset(y.data(),0xcd,n);dec->decode(w,y);
            need(hash(x)==before && !std::memcmp(x.data(),y.data(),n));++total;
            if(w[11]!=DiffMap){++fallback;continue;}
            need(!(n&4095) && k!=2 && k!=7 && k!=4 && k!=5);
            if(load(w.data()+size-5))++second;else ++raw;
            auto rejects=[&](View b){
                try{dec->decode(b,y);}
                catch(const std::runtime_error&){++bad;return;}
                need(false);
            };
            for(size_t len:{size_t(0),header-1,header,size/2,size-1})rejects(w.first(len));
            for(size_t at:{size_t(0),size_t(11),size_t(12),header,size/2,size-1}){
                w[at]^=1;rejects(w);w[at]^=1;
            }
            auto negative=[&](auto edit){
                edit();seal(w,DiffMap,n,size-header);rejects(w);
                std::memcpy(w.data(),wire.data(),size);
            };
            negative([&]{w.back()=23;});
            negative([&]{put(w.data()+size-5,U(n));});
            negative([&]{w[size-13]^=1;});
            if(!load(w.data()+size-5)){
                negative([&]{put(w.data()+header,~U(0));put(w.data()+header+4,U(0));});
            }
            dec->decode(w,y);need(!std::memcmp(x.data(),y.data(),n));
        }
    }
    need(raw && second && fallback);
    puts("total,raw,second,fallback,rejected");
    std::printf("%d,%d,%d,%d,%d\n",total,raw,second,fallback,bad);
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
