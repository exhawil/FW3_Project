#include "duo_win.hpp"
#include "resident.hpp"
#include "route-run.hpp"
#include <filesystem>
#include <fstream>
#include <set>
#include <chrono>
#include <cstdio>
namespace fs=std::filesystem;
using namespace ast3;
using Vec=std::vector<B>;
using Clock=std::chrono::steady_clock;
struct Writer:resident::Destination{
    using Destination::Destination;
    Out reservePackets(size_t n){
        need(n<=data.size());auto x=data.first(n);data=data.subspan(n);return x;
    }
    void charge(uint64_t,uint64_t){}
};
int wmain(int argc,wchar_t** argv)try{
    need(argc==4);int nt=std::stoi(argv[2]),rounds=std::stoi(argv[3]);
    std::string panel=fs::path(argv[1]).filename().string();
    Vec x;
    if(panel=="hold"){
#include "system.inc"
        x=std::move(packed);
        // Hold out an unaligned mix of ordinary compressed streams and
        // repeated fragments. The sources are distinct from the four panels.
        Vec extra;
        for(size_t at=0;at+frame<=x.size();at+=frame){
            auto p=x.data()+at;extra.insert(extra.end(),p,p+frame);
            auto d=extra.data()+at;
            for(size_t j=123457;j+32768<frame;j+=351217)
                std::memcpy(d+j,d+j-111111,32768);
        }
        x.insert(x.end(),extra.begin(),extra.end());
        x.insert(x.begin()+(77u<<20)+199,raw.begin(),raw.end());
    }else{
        std::vector<fs::path> paths;
        for(auto& e:fs::recursive_directory_iterator(argv[1]))if(e.is_regular_file())paths.push_back(e.path());
        std::sort(paths.begin(),paths.end());x.reserve(610000000);
        for(auto& f:paths){
            auto n=fs::file_size(f),pos=x.size();x.resize(pos+n);
            need(bool(std::ifstream(f,std::ios::binary).read((char*)x.data()+pos,n)));
        }
        need(x.size()==610000000 && paths.size()==1000);
    }
    auto dll=fs::absolute("FW3Ast.dll");
    RouteApi api(dll.c_str(),true,nt>1),reader(dll.c_str(),false,nt>1);
    Pool<RouteBase> enc(nt,api),dec(nt,reader);
    Vec wire(x.size()+x.size()/8+65536),y(x.size());
    auto initial=hash(x);uint64_t reference[2]{};
    auto ms=[](auto dt){return std::chrono::duration<double,std::milli>(dt).count();};
    for(int i=-1;i<rounds;++i)for(int j=0;j<2;++j){
        int arm=i<0?j:((i+j)&1);splitActive=arm!=0;
        resident::Borrowed in{x};Writer out(wire);
        std::fill(y.begin(),y.end(),B(0xcd));
        ULONG64 c1=0,c2=0,c3=0;need(QueryProcessCycleTime(GetCurrentProcess(),&c1));
        auto a=Clock::now();pack(in,out,enc);auto b=Clock::now();
        need(QueryProcessCycleTime(GetCurrentProcess(),&c2));need(!in.left());
        View bytes=View(wire).first(wire.size()-out.data.size());
        auto c=Clock::now();resident::restore(bytes,y,dec);auto end=Clock::now();
        need(QueryProcessCycleTime(GetCurrentProcess(),&c3));need(x==y && hash(x)==initial);
        auto fingerprint=hash(bytes);
        if(i<0)reference[arm]=fingerprint;
        need(fingerprint==reference[arm]);
        printf("%s,%d,%d,%d,%zu,%zu,%.4f,%.4f,%llu,%llu,%llu,%llu\n",panel.c_str(),nt,i,arm?154:148,x.size(),bytes.size(),ms(b-a),ms(end-c),c2-c1,c3-c2,initial,fingerprint);
        fflush(stdout);
    }
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
