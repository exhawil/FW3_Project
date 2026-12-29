// Measure creation, data writes and modification times without codec work.
#include "records.hpp"
#include <array>
#include <chrono>
#include <cstdio>
#include <string_view>
using namespace fw3::ast::io;
namespace fs=std::filesystem;
using Clock=std::chrono::steady_clock;
int main(int argc,char** argv) try {
    const bool writes=argc==2 && std::string_view(argv[1])=="writes";
    const bool sweep=argc==2 && std::string_view(argv[1])=="workers";
    if(argc!=1 && !writes && !sweep)return 5;
    constexpr unsigned width=24,groups=128,count=groups*width;
    auto base=std::chrono::floor<std::chrono::seconds>(Modified::clock::now())-std::chrono::hours(24);
    auto stamp=[&](std::size_t i)->Modified{return base+std::chrono::microseconds(i*1234);};
    std::array<std::uint8_t,4096> data;
    for(unsigned i=0;i<data.size();++i)data[i]=std::uint8_t(i);
    constexpr std::array<unsigned,6> lanes{6,10,14,20,28,40};
    std::puts(sweep?"pass,workers,files,ms":writes?"pair,overlapped,files,ms":"pair,inline_stamp,files,ms");
    for(unsigned pass=0;pass<=(sweep?3u:6u);++pass)for(unsigned k=0;k<(sweep?lanes.size():2);++k) {
        auto workers=sweep?lanes[(pass%2?lanes.size()-1-k:k)]:20u;
        bool alternate=(pass+k)%2;
        bool same=writes || sweep || alternate;
        auto root=fs::path("stamp-"+std::to_string(Clock::now().time_since_epoch().count()));
        if(!fs::create_directory(root))return 1;
        auto name=[&](auto i){return root/std::to_string(i);};
        auto start=Clock::now();
        dispatch(groups,workers,1,workers,[&]{return [&](auto g){
            OutputBatch batch(!writes || alternate);
            for(unsigned j=0;j<width;++j) {
                auto i=g*width+j;
                if(same)batch.submit(name(i),data,stamp(i));
                else batch.submit(name(i),data);
            }
            batch.finish();
        };});
        if(!same)dispatch(count,20,1,20,[&]{return [&](auto i){fs::last_write_time(name(i),stamp(i));};});
        auto ms=std::chrono::duration<double,std::milli>(Clock::now()-start).count();
        for(unsigned i=0;i<count;++i) {
            auto p=name(i);
            if(fs::last_write_time(p)!=stamp(i))return 2;
            File f(p,File::Mode::read);
            if(f.size()!=data.size())return 3;
            std::array<std::uint8_t,4096> restored;
            f.read(0,restored);
            if(restored!=data)return 4;
            f.close();
            fs::remove(p);
        }
        fs::remove(root);
        std::printf("%u,%u,%u,%.3f\n",pass,sweep?workers:unsigned(alternate),count,ms);
        std::fflush(stdout);
    }
    return 0;
} catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}

