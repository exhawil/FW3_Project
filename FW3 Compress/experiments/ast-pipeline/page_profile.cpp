// Isolate the odd-numbered files left after the revision groups are removed.
#include "trial_codec.hpp"
#include <chrono>
#include <fstream>
#include <vector>

namespace {
using Clock=std::chrono::steady_clock;
constexpr unsigned unit=4096,width=24,groups=250,raw=width*unit,cap=raw+4096;
struct Batch {
    std::array<Byte,cap> data;
    std::array<std::uint64_t,width> digest;
    std::size_t size;
};
}
int main(int argc,char** argv) try {
    if(argc!=2 || std::string_view(argv[1])=="--help") {
        std::puts("ast_pages samples.dat");
        return argc==2?0:2;
    }
    std::ifstream file(fs::path(argv[1]),std::ios::binary);
    std::vector<Byte> arena(groups*raw*2);
    require(bool(file.read(reinterpret_cast<char*>(arena.data()),arena.size())) && file.peek()==EOF);
    auto expected=std::make_unique_for_overwrite<Batch[]>(groups);
    auto actual=std::make_unique_for_overwrite<Batch[]>(groups);
    std::puts("workers,pass,direct,encoded_bytes,ms");
    for(unsigned workers:{1u,20u})for(unsigned pass=0;pass<=20;++pass)for(unsigned k=0;k<2;++k) {
        bool direct=(pass+k)%2;
        auto start=Clock::now();
        io::dispatch(groups,workers,1,workers,[&] {
            return [&,enc=std::make_unique<Encoder>(),scratch=std::make_unique_for_overwrite<Byte[]>(raw)](std::size_t g) {
                auto& result=actual[g];
                auto out=io::Data(result.data);
                std::array<io::View,width> pages;
                for(unsigned j=0;j<width;++j) {
                    pages[j]={arena.data()+g*raw*2+(2*j+1)*unit,unit};
                    if(!direct)std::memcpy(scratch.get()+j*unit,pages[j].data(),unit);
                }
                std::size_t used=0;
                for(unsigned j=0;j<width;++j) {
                    auto [n,h]=direct
                        ?enc->encode<unit>(pages[j],0,out.subspan(used),std::span<const io::View>(pages.data(),j))
                        :(*enc)(io::View(scratch.get(),(j+1)*unit),j*unit,out.subspan(used));
                    used+=n;
                    result.digest[j]=h;
                }
                result.size=used;
            };
        });
        auto elapsed=std::chrono::duration<double,std::milli>(Clock::now()-start).count();
        std::size_t sum=0;
        for(unsigned g=0;g<groups;++g) {
            auto& a=actual[g];auto& b=expected[g];
            if(workers==1&&!pass&&!k) {
                b.size=a.size;
                b.digest=a.digest;
                std::copy_n(a.data.begin(),a.size,b.data.begin());
            }
            require(a.size==b.size && a.digest==b.digest && std::equal(a.data.begin(),a.data.begin()+a.size,b.data.begin()));
            sum+=a.size;
        }
        std::printf("%u,%u,%d,%zu,%.6f\n",workers,pass,int(direct),sum,elapsed);
    }
    return 0;
} catch(const std::exception& e) {std::fprintf(stderr,"%s\n",e.what());return 1;}

