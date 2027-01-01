#pragma once
// x64 Windows diagnostic for the two archived lzbench adapters.
#include "codecs.h"
#include <windows.h>
#include <psapi.h>
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <source_location>
#include <thread>
#include <string_view>
#include <vector>
namespace fs=std::filesystem;
using Bytes=std::vector<char>;
static void check(bool ok,const std::source_location& at=std::source_location::current()){
    if(!ok)throw std::runtime_error(std::string(at.file_name())+" line "+std::to_string(at.line()));
}
constexpr size_t block=4u<<20, capacity=block+block/8;
struct Adapter{
    HMODULE lib;
    decltype(&ai) init;
    decltype(&af) release;
    decltype(&ac) encode,decode;
    explicit Adapter(const fs::path& file){
        lib=LoadLibraryW(fs::absolute(file).c_str());check(lib!=nullptr);
        init=(decltype(init))GetProcAddress(lib,"?ai@@YAPEAD_K00@Z");
        release=(decltype(release))GetProcAddress(lib,"?af@@YAXPEAD@Z");
        encode=(decltype(encode))GetProcAddress(lib,"?ac@@YA_JPEAD_K01PEAUcodec_options_t@@@Z");
        decode=(decltype(decode))GetProcAddress(lib,"?ad@@YA_JPEAD_K01PEAUcodec_options_t@@@Z");
        check(init && release && encode && decode);
    }
    ~Adapter(){FreeLibrary(lib);}
};
struct Context{
    Adapter& a;
    codec_options_t opt{};
    explicit Context(Adapter& api):a(api){opt.work_mem=a.init(block,0,0);check(opt.work_mem);}
    ~Context(){a.release(opt.work_mem);}
    size_t pack(char* p,size_t n,char* buf){
        auto bytes=a.encode(p,n,buf,capacity,&opt);
        check(bytes>10 && bytes<=capacity);
        return size_t(bytes);
    }
    void restore(char* buf,size_t bytes,char* raw,char* out,size_t n){
        std::fill_n(out,n,char(0xcd));
        check(a.decode(buf,bytes,out,n,&opt)==int64_t(n));
        check(!std::memcmp(raw,out,n));
    }
};
