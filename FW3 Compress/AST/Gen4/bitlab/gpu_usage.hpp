#pragma once
#include <atomic>
#include <cstddef>
namespace g4 {
// Count requested device-buffer bytes, excluding the driver, host pinning,
// user applications and any CUDA implementation-private allocations.
struct BufferUsage {
    std::atomic<size_t> live{}, peak{};
    void add(size_t bytes) {
        const auto value=live.fetch_add(bytes)+bytes;
        size_t old=peak.load();
        while(old<value && !peak.compare_exchange_weak(old,value)) {}
    }
    void minus(size_t bytes) {live.fetch_sub(bytes);}
};
inline BufferUsage gpuUsage;
}
