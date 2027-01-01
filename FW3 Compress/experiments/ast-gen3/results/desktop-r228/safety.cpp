#include "duo_win.hpp"
#include "resident.hpp"
#include "route-run.hpp"
#include <filesystem>
#include <fstream>
#include <cstdio>
#include <chrono>
#include <string>
#include "resident-window.hpp"
using namespace ast3;
namespace fs=std::filesystem;
using Bytes=std::vector<B>;
using Clock=std::chrono::steady_clock;
struct Writer:resident::Destination {
    using Destination::Destination;
    void charge(size_t,size_t){}
    Out reservePackets(size_t n){need(n<=data.size());auto r=data.first(n);data=data.subspan(n);return r;}
};

struct CheckWriter:Writer{
    using Writer::Writer;
    uint64_t raw=0,stored=0;size_t charged=0;
    void charge(size_t n,size_t z){raw+=n;stored+=z;++charged;}
};
int wmain(int argc,wchar_t** argv)try{
    auto dll=fs::absolute(L"FW3Ast.dll");
    RouteApi api(dll.c_str(),true,true),reader(dll.c_str(),false,true);
    Pool<RouteBase> decoder(20,reader);
    puts("width,bytes,depth,jobs,reused,links,wire,exact,smallReject,damageReject");
    for(unsigned width:{7u,8u,20u,32u}){
        Pool<RouteBase> encoder(width,api);
        for(int step:{-1,0,1,2,3}){
            const size_t n=step<2?2*groupBytes+step:step==2?3*groupBytes+1:4*groupBytes+131071;
            Bytes raw(n),out(n+n/4+room),saved,result(n);
            uint64_t state=0xC3D57237;
            for(size_t i=0;i<n;++i){
                state^=state<<13;state^=state>>7;state^=state<<17;
                raw[i]=B((i/frame)%5==0?state:(state&15));
            }
            for(size_t p=0;p+frame*4<=n;p+=groupBytes){
                std::memcpy(raw.data()+p+frame,raw.data()+p,frame);
                std::memcpy(raw.data()+p+frame*3+32,raw.data()+p+frame*2,frame/3);
            }
            auto h=hash(raw);auto depth=chooseDepth(raw,width);
            need(depth==(width==7||step==-1?0:step==0?2:step==1?3:4));
            size_t charged=0;uint64_t stored=0;
            for(unsigned run=0;run<2;++run){
                resident::Borrowed in{View{raw}};CheckWriter dst(out);
                auto counts=run && depth?windowPack(in,dst,encoder,depth):pack(in,dst,encoder);
                auto wire=View(out).first(out.size()-dst.data.size());
                need(!in.left() && counts.reused && dst.raw==n && hash(raw)==h);
                if(!run){
                    saved.assign(wire.begin(),wire.end());charged=dst.charged;stored=dst.stored;
                    std::fill(out.begin(),out.end(),0xdc);continue;
                }
                need(charged==dst.charged && stored==dst.stored && saved.size()==wire.size() && !std::memcmp(wire.data(),saved.data(),wire.size()));
                resident::restore(wire,result,decoder);need(raw==result);
                saved.back()^=1;
                bool reject=false;
                try{resident::restore(saved,result,decoder);}catch(const std::runtime_error&){reject=true;}
                need(reject);
                bool shortOut=false;
                try{
                    resident::Borrowed bad{View{raw}};CheckWriter tinyWriter(Out(out).first(31));
                    if(depth)windowPack(bad,tinyWriter,encoder,depth);else pack(bad,tinyWriter,encoder);
                }catch(const std::runtime_error&){shortOut=true;}
                need(shortOut && hash(raw)==h);
                printf("%u,%zu,%u,%zu,%zu,%zu,%zu,1,1,1\n",width,n,depth,counts.jobs,counts.reused,counts.links,wire.size());fflush(stdout);
            }
        }
    }
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
