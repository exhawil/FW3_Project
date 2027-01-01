// Isolate the cost of creating independent outputs. All cases use the same
// synchronous handles. Concurrent worker times overlap and are not wall time.
#include "dispatch.hpp"
#include "file.hpp"
#include <array>
#include <chrono>
#include <cstdio>
#include <string_view>
using namespace fw3::ast::io;
namespace fs=std::filesystem;
using Clock=std::chrono::steady_clock;
int main(int argc,char** argv) try {
    const bool spread=argc==2 && std::string_view(argv[1])=="spread";
    if(argc!=1 && !spread)return 7;
    constexpr unsigned count=1536;
    constexpr unsigned orders[][4]={{0,1,3,2},{1,2,0,3},{2,3,1,0},{3,0,2,1}};
    auto base=std::chrono::floor<std::chrono::seconds>(Modified::clock::now())-std::chrono::hours(24);
    auto stamp=[&](unsigned i){return base+std::chrono::microseconds(i*1234);};
    std::array<std::uint8_t,4096> data{};
    for(unsigned i=0;i<data.size();++i)data[i]=std::uint8_t(i);
    std::puts("round,files,bytes,stamp,folders,wall_ms,create_us,write_us,stamp_us,close_us");
    for(unsigned round=0;round<4;++round)for(auto mode:orders[round]) {
        auto dir=fs::absolute("cost-"+std::to_string(Clock::now().time_since_epoch().count()));
        if(!fs::create_directory(dir))return 1;
        std::vector<fs::path> paths;
        const auto folders=spread?(1u<<(mode*2)):1u;
        std::vector<fs::path> parents;
        for(unsigned i=0;i<folders;++i) {
            parents.push_back(dir/("dir-"+std::to_string(100+i)));
            if(!fs::create_directory(parents.back()))return 1;
        }
        for(unsigned i=0;i<count;++i)paths.push_back(parents[i%folders]/std::to_string(i));
        std::vector<std::array<Clock::duration,4>> times(count);
        const auto bytes=(spread || (mode&1))?data.size():0;
        const bool modified=spread || (mode&2)!=0;
        auto start=Clock::now();
        dispatch(count,20,1,20,[&]{return [&](std::size_t i){
            auto a=Clock::now();
            File f(paths[i],File::Mode::create);
            auto b=Clock::now();
            if(bytes)f.write(0,data);
            auto c=Clock::now();
            if(modified)f.setModified(stamp(unsigned(i)));
            auto d=Clock::now();
            f.close();
            times[i]={b-a,c-b,d-c,Clock::now()-d};
        };});
        auto ms=std::chrono::duration<double,std::milli>(Clock::now()-start).count();
        std::array<double,4> us{};
        for(unsigned i=0;i<count;++i) {
            auto& p=paths[i];
            if(modified && fs::last_write_time(p)!=stamp(i))return 2;
            File f(p,File::Mode::read);
            if(f.size()!=bytes)return 3;
            if(bytes) {
                std::array<std::uint8_t,4096> restored;
                f.read(0,restored);
                if(restored!=data)return 4;
            }
            f.close();
            if(!fs::remove(p))return 5;
            for(unsigned j=0;j<4;++j)
                us[j]+=std::chrono::duration<double,std::micro>(times[i][j]).count()/count;
        }
        for(auto& p:parents)if(!fs::remove(p))return 6;
        if(!fs::remove(dir))return 6;
        std::printf("%u,%u,%zu,%d,%u,%.3f,%.3f,%.3f,%.3f,%.3f\n",round,count,bytes,int(modified),folders,
                    ms,us[0],us[1],us[2],us[3]);
        std::fflush(stdout);
    }
    return 0;
} catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
