#include <filesystem>
#include <algorithm>
#include <fstream>
#include <vector>
#include <cstring>
#include <cstdio>
namespace fs=std::filesystem;
int wmain(int argc,wchar_t** argv)try{
    if(argc!=3)return 1;
    std::vector<char> x(1<<20),y(1<<20);
    size_t n=0,m=0,bytes=0;
    for(auto& e:fs::recursive_directory_iterator(argv[2])){
        if(e.is_symlink())return 2;
        if(e.is_regular_file())++m;
    }
    for(auto& e:fs::recursive_directory_iterator(argv[1])){
        if(!e.is_regular_file())continue;
        auto other=fs::path(argv[2])/e.path().lexically_relative(argv[1]);
        if(e.file_size()!=fs::file_size(other) || e.last_write_time()!=fs::last_write_time(other))return 3;
        std::ifstream a(e.path(),std::ios::binary),b(other,std::ios::binary);
        if(!a || !b)return 4;
        auto left=e.file_size();
        while(left){
            auto z=std::min<size_t>(left,x.size());
            if(!a.read(x.data(),z) || !b.read(y.data(),z) || std::memcmp(x.data(),y.data(),z))return 5;
            left-=z;bytes+=z;
        }
        ++n;
    }
    if(n!=118 || m!=n || bytes<(128u<<20))return 6;
    return 0;
}catch(...){return 7;}
