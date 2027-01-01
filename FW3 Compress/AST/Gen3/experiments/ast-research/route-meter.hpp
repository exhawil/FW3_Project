#pragma once
#include <chrono>
#include <cstdint>
namespace routeMeter {
using Tick=uint64_t;
#ifdef SCOUT_COUNT
inline thread_local Tick counts[20]{};
#endif
inline thread_local Tick cells[12]{};
inline Tick now(){
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}
struct Watch {
    unsigned k;
    Tick start=now();
    ~Watch(){cells[k]+=now()-start;}
};
}
