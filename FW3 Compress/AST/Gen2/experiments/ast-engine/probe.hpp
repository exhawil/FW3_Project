#pragma once
// Built only in the separate diagnostic configuration. Each async worker
// writes its own counters. No I/O, locks or allocations in a measured block.
#include <array>
#include <chrono>
#include <cstdint>
namespace astprobe {
using U=std::uint64_t;
inline U now() noexcept {
    using namespace std::chrono;
    return duration_cast<nanoseconds>(steady_clock::now().time_since_epoch()).count();
}
enum Metric : unsigned {
    sequences,entropy,literals,tables,execute,decodeLiterals,
    engine,check,configure,codec,digest,tag,store,outerDigest,inputCopy,outputCopy,
    external,fallback,frameScan,
    recipe0,method0=recipe0+9,bin0=method0+4,total=bin0+4
};
struct Row { U calls{},bytes{},ns{},output{}; };
struct alignas(64) Data {
    std::array<Row,total> rows{};
    U start{},end{},cycles{},jobs{},longest{},lastStart{},lastSize{},id{};
    U cpuNs{},firstCpu{},lastCpu{},cpuSamples{};
};
inline thread_local Data* current=nullptr;
inline void add(unsigned k,U start,U bytes,U out=0) noexcept {
    if(!current)return;
    auto& r=current->rows[k];
    r.ns+=now()-start;
    ++r.calls;r.bytes+=bytes;r.output+=out;
}
struct Scope {
    unsigned k; U bytes,start=now();
    ~Scope(){add(k,start,bytes);}
};
inline unsigned bin(U n) noexcept {return bin0+(n<4096?0:n<65536?1:n<524288?2:3);}
}
