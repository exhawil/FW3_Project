#pragma once
#include "bits.hpp"
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>

namespace g4 {
using Clock=std::chrono::steady_clock;
inline double now() {return std::chrono::duration<double,std::milli>(Clock::now().time_since_epoch()).count();}
namespace fs=std::filesystem;
inline const fs::path base="../AST948Bench1231";
inline const std::string groups[]{"01-easy","02-medium","03-hard","04-random","silesia"};
inline fs::path file(u32 set,u32 id) {
    if(set==4) return base/"silesia.tar";
    char a[32];
    std::snprintf(a,sizeof(a),"%04u.bin",id);
    return base/"Baseline"/groups[set]/a;
}
inline Bytes load(const fs::path &path,u64 start,u32 size) {
    std::ifstream in(path,std::ios::binary);
    Bytes b(size);
    if(!in.seekg(start).read(reinterpret_cast<char*>(b.data()),size)) throw std::runtime_error("read "+path.string());
    return b;
}
inline Tape noise(u32 n,u64 seed) {
    std::mt19937_64 rng(seed);
    Tape x(n);
    while(x.n<n) x.put(rng(),std::min(64u,n-x.n));
    return x;
}
inline Tape shifted(const Tape &x,u32 off,bool junk) {
    Tape t(x.n+16);
    t.put(junk?~0ull:0ull,off);
    t.append(x,0,x.n);
    t.put(junk?~0ull:0ull,7);
    return Tape::read(t.bytes(),off,x.n);
}
inline Tape repeats(u32 period,u32 n,u64 seed) {
    Tape x=noise(std::min(period,n),seed);
    if(x.n<n) x.copy(x.n,n-x.n);
    return x;
}
inline Tape drop(u32 step,u32 cap,u64 seed) {
    const u32 n=frameBits/2;
    Tape x=noise(n,seed);
    std::mt19937 rng(u32(seed)+5);
    for(u32 p=0;p<n;) {
        const u32 k=std::min(n-p,step/2+u32(rng()%step));
        x.append(x,p,k);
        p+=k+1+u32(rng()%cap);
    }
    return x;
}
inline std::vector<Tape> sample(u32 group,u32 id,u32 size,u32 first,u32 step) {
    std::vector<Tape> a;
    for(u32 i=0;i<size;++i) {
        auto b=load(file(group,id),u64(first+i*step)*byteCount(frameBits),byteCount(frameBits));
        a.emplace_back(Tape::read(b,0,frameBits));
    }
    return a;
}
inline void writeBytes(const fs::path &p,View v) {
    std::ofstream f(p,std::ios::binary);
    if(!f.write(reinterpret_cast<const char*>(v.data()),v.size())) throw std::runtime_error("write "+p.string());
}
} // namespace g4
