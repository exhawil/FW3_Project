// Measure whole stream processing in RAM with input/output copy costs.
#include "duo_win.hpp"
#include "stream.hpp"
#include "route-run.hpp"
#include <filesystem>
#include <fstream>
#include <chrono>
#include <cstdio>
namespace fs=std::filesystem;
using namespace ast3;
using Clock=std::chrono::steady_clock;
struct In{
    View v;
    uint64_t left(){return v.size();}
    void read(Out y,bool=false){need(y.size()<=v.size());std::memcpy(y.data(),v.data(),y.size());v=v.subspan(y.size());}
};
struct Outfile{
    Out v;
    uint64_t expected;
    size_t pos=0;
    void write(View x){need(x.size()<=v.size()-pos);std::memcpy(v.data()+pos,x.data(),x.size());pos+=x.size();}
    void charge(uint64_t,uint64_t){}
};
int wmain(int argc,wchar_t** argv)try{
    need(argc==6);
    const unsigned threads=std::stoul(argv[2]);
    const unsigned round=std::stoul(argv[3]);
    const unsigned count=std::stoul(argv[4]);
    const unsigned arm=std::stoul(argv[5]);
    std::vector<fs::path> paths;
    for(auto& e:fs::recursive_directory_iterator(argv[1]))if(e.is_regular_file())paths.push_back(e.path());
    std::sort(paths.begin(),paths.end());
    std::vector<B> x;
    x.reserve(610000000);
    for(auto& f:paths){
        auto n=fs::file_size(f),pos=x.size();
        x.resize(pos+n);
        need(bool(std::ifstream(f,std::ios::binary).read((char*)x.data()+pos,n)));
    }
    need(x.size()==610000000 && paths.size()==1000);
    std::vector<B> archive(x.size()+x.size()/8+65536),y(x.size());
    auto dll=fs::absolute("FW3Ast.dll");
    RouteApi api(dll.c_str(),true,threads>1),reader(dll.c_str(),false,threads>1);
    Pool<RouteBase> enc(threads,api),dec(threads,reader);
    auto ms=[](auto dt){return std::chrono::duration<double,std::milli>(dt).count();};
    for(unsigned k=0;k<count;++k){
        In in{x};Outfile writer{archive,x.size()};
        auto t=Clock::now();
        pack(in,writer,enc);
        auto a=Clock::now();
        need(!in.left());
        In data{View(archive).first(writer.pos)};Outfile out{y,x.size()};
        std::fill(y.begin(),y.end(),B(0xcd));
        auto b=Clock::now();
        unpack(data,out,dec);
        auto end=Clock::now();
        need(!data.left() && out.pos==x.size() && !std::memcmp(x.data(),y.data(),x.size()));
        printf("%s,%u,%u,%u,%u,%zu,%.3f,%.3f,%llu\n",fs::path(argv[1]).filename().string().c_str(),
            arm,threads,round,k,writer.pos,ms(a-t),ms(end-b),hash(View(archive).first(writer.pos)));
        fflush(stdout);
    }
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
