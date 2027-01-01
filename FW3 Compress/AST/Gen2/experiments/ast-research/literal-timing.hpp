#pragma once
#include <chrono>
namespace meter {
using Word=uint64_t;
static thread_local Word stats[16];
static inline Word now(){return std::chrono::duration_cast<std::chrono::nanoseconds>(
    std::chrono::steady_clock::now().time_since_epoch()).count();}
struct Scope{
    unsigned slot;
    Word start=now();
    ~Scope(){stats[slot]+=now()-start;}
};
extern "C" FWEXPORT void takeDuo(Word* dest){
    std::memcpy(dest,stats,sizeof stats);std::memset(stats,0,sizeof stats);
}
}
