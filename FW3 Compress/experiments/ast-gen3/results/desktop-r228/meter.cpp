#include "duo_win.hpp"
#include "resident.hpp"
#include "route-run.hpp"
#include <filesystem>
#include <fstream>
#include <cstdio>
#include <chrono>
#include <string>
using namespace ast3;
namespace fs=std::filesystem;
using Bytes=std::vector<B>;
using Clock=std::chrono::steady_clock;
struct CountsPer {
    std::atomic<uint64_t> ns{},raw{},body{},jobs{},select{};
};
CountsPer counters[3];
unsigned arm;
std::atomic<uint64_t> stages[12];
void (*getStages)(uint64_t*);
struct Timed:RouteBase {
    using RouteBase::RouteBase;
    size_t pack(View x,Out y,Out writable={},bool defer=false,Out predicted={},const B** landed=nullptr){
        auto t=Clock::now();
        U profile=chooseProfile(x,4);
        auto b=Clock::now();
        size_t z;
        if(profile==42)z=sparse::encode<30|128>(x,y,slots,api.parallel,defer,predicted,landed);
        else{ api.select(profile);need(writable.empty());z=active.pack(x,y); }
        auto e=Clock::now();
        uint64_t detail[12];getStages(detail);for(int j=0;j<12;++j)stages[j]+=detail[j];
        auto& v=counters[profile==42?0:profile==74?1:2];
        v.ns+=std::chrono::duration_cast<std::chrono::nanoseconds>(e-b).count();
        v.select+=std::chrono::duration_cast<std::chrono::nanoseconds>(b-t).count();
        v.raw+=x.size();v.body+=z;++v.jobs;
        return z;
    }
};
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
    if(fs::is_directory(dir)){
        b.reserve(610000000);
        for(unsigned i=0;i<1000;++i){
            char part[32];std::snprintf(part,sizeof(part),"%04u.bin",i);add(dir/part);
        }
        need(pos==610000000);
    }else add(dir);
    return b;
}
static double ms(auto elapsed){return std::chrono::duration<double,std::milli>(elapsed).count();}
int wmain(int argc,wchar_t** argv)try{
    need(argc==6);
    auto x=input(argv[1]); auto orig=hash(x);
    unsigned width=std::stoul(argv[2]),rounds=std::stoul(argv[3]);
    std::wstring arms=argv[4];need(!arms.empty());
    if(width==1)need(SetThreadAffinityMask(GetCurrentThread(),1)!=0);
    auto dll=fs::absolute(argv[5]); RouteApi api(dll.c_str(),true,width>1),reader(dll.c_str(),false,width>1);
    getStages=(decltype(getStages))GetProcAddress(api.active.mod,"takeRoute");need(getStages!=nullptr);
    Pool<Timed> team(width,api);
    Pool<RouteBase> decoder(width,reader);
    Bytes data(x.size()+x.size()/4+room),result(x.size());
    puts("threads,trial,arm,raw,bytes,pack,restore,peak,source,wire,jobs,links,saved,n42,raw42,z42,ms42,n74,raw74,z74,ms74,n77,raw77,z77,ms77,select,match,cmd,prep,emit,compact,literal,matchbytes,commands,symbols,litbytes,x,y");
    for(int i=-1;i<int(rounds);++i)for(size_t k=0;k<arms.size();++k){
        arm=arms[(k+size_t(i<0?0:i))%arms.size()]-L'0';
        for(auto& q:stages)q=0;
        for(auto& p:counters)p.ns=p.select=p.raw=p.body=p.jobs=0;
        resident::Borrowed src{View{x}}; Writer dst(data);
        auto a=Clock::now();
        auto stats=pack(src,dst,team);
        auto b=Clock::now();
        need(!src.left());auto wire=View(data).first(data.size()-dst.data.size());
        std::fill(result.begin(),result.end(),0xcd);
        auto c=Clock::now();resident::restore(wire,result,decoder);auto d=Clock::now();
        need(x==result && hash(x)==orig);
        PROCESS_MEMORY_COUNTERS mem{};need(K32GetProcessMemoryInfo(GetCurrentProcess(),&mem,sizeof mem));
        printf("%u,%d,%u,%zu,%zu,%.5f,%.5f,%zu,%016llx,%016llx,%zu,%zu,%zu",width,i,arm,x.size(),wire.size(),ms(b-a),ms(d-c),mem.PeakWorkingSetSize,orig,hash(wire),stats.jobs,stats.links,stats.omitted);
        uint64_t select=0;
        for(auto& p:counters){
            printf(",%llu,%llu,%llu,%.5f",p.jobs.load(),p.raw.load(),p.body.load(),p.ns.load()/1e6);
            select+=p.select.load();
        }
        printf(",%.5f",select/1e6);for(auto& j:stages)printf(",%llu",j.load());puts("");fflush(stdout);
    }
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
