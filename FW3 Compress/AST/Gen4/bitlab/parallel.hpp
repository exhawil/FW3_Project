#pragma once
#include "bits.hpp"
#include <atomic>
#include <exception>
#include <thread>
#include <mutex>
namespace g4 {
template<class F> void parallel(u32 n,u32 threads,F work) {
    if(threads<=1) {for(u32 i=0;i<n;++i) work(i);return;}
    std::atomic<u32> index{0};
    std::mutex guard;
    std::exception_ptr error;
    std::vector<std::jthread> group;
    for(u32 i=0;i<std::min(threads,n);++i) group.emplace_back([&] {
        try {
            for(;;) {
                const u32 j=index.fetch_add(1,std::memory_order_relaxed);
                if(j>=n) break;
                work(j);
            }
        } catch(...) {
            std::lock_guard lock(guard);
            error=std::current_exception();
            index=n;
        }
    });
    group.clear();
    if(error) std::rethrow_exception(error);
}
} // namespace g4
