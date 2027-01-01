#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
namespace fs=std::filesystem;
int wmain(int n,wchar_t** args)try{
    if(n!=4)return 1;
    constexpr size_t block=1u<<20;
    auto scratch=std::make_unique_for_overwrite<unsigned char[]>(3*block);
    auto remaining=fs::file_size(args[1]);
    if(!remaining)return 2;
    std::array<std::ifstream,3> f;
    for(unsigned i=0;i<3;++i){
        if(fs::file_size(args[i+1])!=remaining)return 3;
        f[i].open(fs::path(args[i+1]),std::ios::binary);
        if(!f[i])return 4;
    }
    while(remaining){
        auto count=std::min<std::uintmax_t>(remaining,block);
        for(unsigned i=0;i<3;++i){
            auto p=scratch.get()+i*block;
            if(!f[i].read(reinterpret_cast<char*>(p),count))return 5;
            if(i && std::memcmp(scratch.get(),p,count))return 6;
        }
        remaining-=count;
    }
    for(auto& in:f)if(in.peek()!=std::char_traits<char>::eof() || in.bad() || !in.eof())return 7;
    return 0;
}catch(...){return 8;}
