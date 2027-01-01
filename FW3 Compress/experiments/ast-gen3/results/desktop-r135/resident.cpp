#include "duo_win.hpp"
#include "resident.hpp"
#include "route-run.hpp"
#include <filesystem>
#include <fstream>
#include <chrono>
#include <cstdio>
namespace fs=std::filesystem;
using namespace ast3;
using Clock=std::chrono::steady_clock;
struct In:resident::Source {
    uint64_t raw=0;
    void read(Out x,bool){resident::Source::read(x);}
};
struct Output:resident::Destination{
    using resident::Destination::Destination;
    void charge(uint64_t,uint64_t){}
};
using Vec=std::vector<B>;
int wmain(int argc,wchar_t** argv)try{
    need(argc==5);
    unsigned threads=std::stoul(argv[2]),rounds=std::stoul(argv[3]),reverse=std::stoul(argv[4]);
    std::vector<fs::path> paths;
    for(auto& e:fs::recursive_directory_iterator(argv[1]))if(e.is_regular_file())paths.push_back(e.path());
    std::sort(paths.begin(),paths.end());
    Vec x;x.reserve(610000000);
    for(auto& f:paths){
        auto n=fs::file_size(f),pos=x.size();x.resize(pos+n);
        need(bool(std::ifstream(f,std::ios::binary).read((char*)x.data()+pos,n)));
    }
    need(x.size()==610000000 && paths.size()==1000);
    Vec archive(x.size()+x.size()/8+65536),y(x.size());
    auto dll=fs::absolute("FW3Ast.dll");
    {
        RouteApi api(dll.c_str(),true,threads>1);
        Pool<RouteBase> enc(threads,api);
        In src{x};Output dst(archive);
        pack(src,dst,enc);
        need(!src.left());
        archive.resize(archive.size()-dst.data.size());
    }
    RouteApi reader(dll.c_str(),false,threads>1);
    Pool<RouteBase> dec(threads,reader);
    auto digest=hash(archive);
    auto ms=[](auto dt){return std::chrono::duration<double,std::milli>(dt).count();};
    constexpr int order[]{0,1,3,2};
    for(int k=-1;k<int(rounds);++k)for(int i=0;i<4;++i){
        int mode=(order[reverse?3-i:i]+std::max(0,k))%4;
        std::fill(y.begin(),y.end(),B(0xcd));
        ULONG64 c1=0,c2=0;
        need(QueryProcessCycleTime(GetCurrentProcess(),&c1));
        auto t=Clock::now();
        Counts stats;
        switch(mode){
        case 0:stats=resident::restore<false,false>(archive,y,dec);break;
        case 1:stats=resident::restore<true,false>(archive,y,dec);break;
        case 2:stats=resident::restore<false,true>(archive,y,dec);break;
        case 3:stats=resident::restore(archive,y,dec);break;
        }
        auto end=Clock::now();
        need(QueryProcessCycleTime(GetCurrentProcess(),&c2));
        need(!std::memcmp(x.data(),y.data(),x.size()) && hash(archive)==digest);
        printf("%s,%u,%d,%d,%zu,%.4f,%llu,%zu,%zu,%llu\n",fs::path(argv[1]).filename().string().c_str(),
            threads,k,mode+134,archive.size(),ms(end-t),c2-c1,stats.jobs,stats.links,digest);
        fflush(stdout);
    }
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
