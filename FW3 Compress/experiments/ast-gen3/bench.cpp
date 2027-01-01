#include "schedule.hpp"
#include "duo_win.hpp"
#include <filesystem>
#include <fstream>
#include <cstdio>
#include <chrono>
#include <random>
#include <string>
using namespace ast3;
namespace fs=std::filesystem;
using Bytes=std::vector<B>;
using Clock=std::chrono::steady_clock;
static Bytes input(const fs::path& dir){
    Bytes b;
    if(dir=="synth"){
        std::mt19937 rng(100257);
        b.resize(frame*48);
        for(U i=0;i<48;++i){
            auto p=b.data()+frame*i;
            if(i%4==0){
                U d=2*rng()+1,a=rng();
                for(size_t j=0;j<frame;j+=4,a+=d)put(p+j,a);
            }else if(i%4==1){
                auto period=i==1?16:13+rng()%37000;
                for(size_t j=0;j<frame;++j)p[j]=j>=period?p[j-period]:i==1?B(1+j*16):B(rng());
            }else if(i%4==2){
                for(size_t j=0;j<frame;++j)p[j]=(j/page)%4==3?p[j-page]:B(rng());
            }else{
                for(size_t j=0;j<frame;++j)p[j]=B(rng());
            }
        }
    }else if(fs::is_directory(dir)){
        b.resize(610000000);
        size_t pos=0;
        for(unsigned i=0;i<1000;++i){
            char part[32];std::snprintf(part,sizeof(part),"%04u.bin",i);
            auto path=dir/part;auto n=fs::file_size(path);
            std::ifstream f(path,std::ios::binary);
            need(n<=b.size()-pos && f.read((char*)b.data()+pos,n));pos+=n;
        }
        need(pos==b.size());
    }else{
        auto n=fs::file_size(dir);need(n && n<=1024ull*1024*1024);
        b.resize(n);std::ifstream f(dir,std::ios::binary);
        need(bool(f.read((char*)b.data(),n)));
    }
    return b;
}
static double ms(auto elapsed){return std::chrono::duration<double,std::milli>(elapsed).count();}
int wmain(int argc,wchar_t** argv)try{
    need(argc==6);
    Api api(argv[1]);auto x=input(argv[2]);
    unsigned width=std::stoul(argv[3]);int rounds=std::stoi(argv[4]);
    std::wstring arms=argv[5];need(rounds>=1 && rounds<=32 && !arms.empty());
    for(auto c:arms)need((c>=L'0' && c<=L'9') || (c>=L'A' && c<=L'F'));
    if(width==1)need(SetThreadAffinityMask(GetCurrentThread(),1)!=0);
    auto count=(x.size()+frame-1)/frame;
    Bytes data((header+room)*count),results(x.size());
    std::vector<Job> jobs;
    for(size_t i=0;i<count;++i){
        size_t len=std::min(frame,x.size()-i*frame);
        jobs.push_back({View(x).subspan(i*frame,len),Out(data).subspan(i*(room+header),room+header),Out(results).subspan(i*frame,len)});
    }
    auto original=hash(x);
    Pool<DuoBase> team(width,api);
    puts("threads,trial,policy,raw,bytes,pack_ms,unpack_ms,duo,raw_blocks,cycle,linear,pages,repair,direct,peak_ws,source,wire,linked,bundle");
    for(int t=-1;t<rounds;++t)for(size_t k=0;k<arms.size();++k){
        auto cpolicy=arms[(k+size_t(t<0?0:t))%arms.size()];
        auto m=cpolicy>=L'A'?10+cpolicy-L'A':cpolicy-L'0';
        auto a=Clock::now();
        team.run(jobs,Policy(m),true);
        auto b=Clock::now();
        U tags[9]{};size_t z=0;uint64_t fingerprint=0;
        for(auto& j:jobs){
            need(j.length && j.length<=j.packet.size() && j.wire()[11]<=Bundle);
            ++tags[j.wire()[11]];z+=j.length;
            fingerprint=hash(j.wire(),fingerprint);
        }
        std::fill(results.begin(),results.end(),0xcd);
        auto c=Clock::now();
        team.run(jobs,Policy(m),false);
        auto d=Clock::now();
        need(x==results && hash(x)==original);
        PROCESS_MEMORY_COUNTERS mem{};
        need(K32GetProcessMemoryInfo(GetCurrentProcess(),&mem,sizeof mem));
        printf("%u,%d,%d,%zu,%zu,%.6f,%.6f,%u,%u,%u,%u,%u,%u,%u,%zu,%016llx,%016llx,%u,%u\n",
               width,t,m,x.size(),z,ms(b-a),ms(d-c),tags[0],tags[1],tags[2],tags[3],tags[4],tags[5],tags[6],
               mem.PeakWorkingSetSize,(unsigned long long)original,(unsigned long long)fingerprint,tags[7],tags[8]);
        std::fflush(stdout);
    }
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
