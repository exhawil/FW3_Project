#include "duo_win.hpp"
#include "resident.hpp"
#include "route-run.hpp"
#include <filesystem>
#include <fstream>
#include <cstdio>
#include <chrono>
#include <string>
#include "../desktop-r228/resident-window.hpp"
using namespace ast3;
namespace fs=std::filesystem;
using Bytes=std::vector<B>;
using Clock=std::chrono::steady_clock;
struct Writer:resident::Destination {
    using Destination::Destination;
    void charge(size_t,size_t){}
    Out reservePackets(size_t n){need(n<=data.size());auto r=data.first(n);data=data.subspan(n);return r;}
};
static Bytes input(const fs::path& dir){
    Bytes b;size_t pos=0;
    auto add=[&](fs::path p){
        auto n=fs::file_size(p);need(n<=1073741824-pos);
        b.resize(pos+n);std::ifstream f(p,std::ios::binary);
        need(bool(f.read((char*)b.data()+pos,n)));pos+=n;
    };
    if(dir==L"drivers" || dir==L"managed" || dir==L"libraries" || dir==L"programs"){
        wchar_t root[MAX_PATH];auto n=GetWindowsDirectoryW(root,MAX_PATH);need(n && n<MAX_PATH);
        std::vector<fs::path> files;
        bool native=dir==L"drivers";
        auto base=fs::path(root)/(native?L"System32/drivers":L"assembly/NativeImages_v4.0.30319_64");
        bool system=dir==L"libraries" || dir==L"programs";
        if(system)base=fs::path(root)/L"System32";
        for(auto& entry:fs::recursive_directory_iterator(base,fs::directory_options::skip_permission_denied)){
            if((system && entry.path().parent_path()!=base) || !entry.is_regular_file() || entry.path().extension()!=(native?L".sys":dir==L"programs"?L".exe":L".dll"))continue;
            auto sz=entry.file_size();
            if(sz>=32768 && sz<=16u<<20 && !(GetFileAttributesW(entry.path().c_str())&FILE_ATTRIBUTE_REPARSE_POINT))files.push_back(entry.path());
        }
        std::sort(files.begin(),files.end());
        for(auto& p:files){
            if(!std::ifstream(p,std::ios::binary))continue;
            add(p);if(pos>=256u<<20)break;
        }
        need(pos>32u<<20);
    }else if(fs::is_directory(dir)){
        b.reserve(610000000);
        for(unsigned i=0;i<1000;++i){
            char part[32];std::snprintf(part,sizeof(part),"%04u.bin",i);add(dir/part);
        }
        need(pos==610000000);
    }else add(dir);
    return b;
}
static double ms(auto elapsed){return std::chrono::duration<double,std::milli>(elapsed).count();}
static unsigned variant;
static void (*setTrial)(unsigned);
struct Bench:RouteBase{
    using RouteBase::RouteBase;
    size_t pack(View x,Out y,Out writable={},bool defer=false,Out predicted={},const B** landed=nullptr){
        setTrial(variant);
        return RouteBase::pack(x,y,writable,defer,predicted,landed);
    }
};
int wmain(int argc,wchar_t** argv)try{
    need(argc==6);
    auto x=input(argv[1]); auto orig=hash(x);
    unsigned width=std::stoul(argv[2]),rounds=std::stoul(argv[3]);
    std::wstring arms=argv[4];need(!arms.empty());
    if(width==1)need(SetThreadAffinityMask(GetCurrentThread(),1)!=0);
    auto dll=fs::absolute(argv[5]); RouteApi api(dll.c_str(),true,width>1),reader(fs::absolute(L"release.dll").c_str(),false,width>1);
    setTrial=(decltype(setTrial))GetProcAddress(api.active.mod,"setTrial");need(setTrial!=nullptr);
    Pool<Bench> team(width,api);
    Pool<RouteBase> decoder(width,reader);
    Bytes data(x.size()+x.size()/4+room),result(x.size());
    puts("threads,trial,arm,raw,bytes,pack,restore,peak,source,wire,jobs,links,saved,depth");
    for(int i=-1;i<int(rounds);++i)for(size_t k=0;k<arms.size();++k){
        unsigned arm=arms[(k+size_t(i<0?0:i))%arms.size()]-L'0';
        need(arm<=5); variant=arm;
        resident::Borrowed src{View{x}}; Writer dst(data);
        auto a=Clock::now();
        auto depth=chooseDepth(x,width);
        auto stats=depth?windowPack(src,dst,team,depth):pack(src,dst,team);
        auto b=Clock::now();
        need(!src.left());auto wire=View(data).first(data.size()-dst.data.size());
        std::fill(result.begin(),result.end(),0xcd);
        auto c=Clock::now();resident::restore(wire,result,decoder);auto d=Clock::now();
        need(x==result && hash(x)==orig);
        PROCESS_MEMORY_COUNTERS mem{};need(K32GetProcessMemoryInfo(GetCurrentProcess(),&mem,sizeof mem));
        printf("%u,%d,%u,%zu,%zu,%.5f,%.5f,%zu,%016llx,%016llx,%zu,%zu,%zu",width,i,arm,x.size(),wire.size(),ms(b-a),ms(d-c),mem.PeakWorkingSetSize,orig,hash(wire),stats.jobs,stats.links,stats.omitted);
        printf(",%u\n",depth);fflush(stdout);
    }
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
