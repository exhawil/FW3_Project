#include <filesystem>
#include <fstream>
#include <memory>
#include <cstdio>
#include <cstring>
namespace fs=std::filesystem;
int wmain(int argc,wchar_t** argv){
    if(argc!=3)return 1;
    constexpr size_t chunk=1u<<20;
    auto a=std::make_unique<char[]>(chunk),b=std::make_unique<char[]>(chunk);
    size_t count=0,restored=0;
    for(auto& e:fs::recursive_directory_iterator(argv[1])){
        auto path=fs::path(argv[2])/e.path().lexically_relative(argv[1]);
        if(e.is_directory()){if(!fs::is_directory(path))return 2;continue;}
        if(e.file_size()!=fs::file_size(path) || e.last_write_time()!=fs::last_write_time(path))return 3;
        std::ifstream x(e.path(),std::ios::binary),y(path,std::ios::binary);
        if(!x || !y)return 4;
        for(auto n=e.file_size();n;){
            auto m=std::min<size_t>(n,chunk);
            if(!x.read(a.get(),m) || !y.read(b.get(),m) || std::memcmp(a.get(),b.get(),m))return 5;
            n-=m;
        }
        ++count;
    }
    for(auto& e:fs::recursive_directory_iterator(argv[2]))restored+=e.is_regular_file();
    return count==1000 && count==restored?0:6;
}
