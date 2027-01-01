#pragma once
#include <algorithm>
#include <atomic>
#include <cstddef>
#include <exception>
#include <mutex>
#include <thread>
#include <stdexcept>
#include <vector>

namespace fw3::ast::io {
// A lane owns one codec context and its buffers for the entire transfer.
// On the first failure, stop issuing files and drain outstanding calls before
// the caller releases the archive handle or publishes the output directory.
template<class Factory>
void dispatch(std::size_t count,unsigned requested,std::size_t laneBytes,
              std::size_t budget,Factory factory) {
    if(!count)return;
    if(!laneBytes || budget<laneBytes)throw std::invalid_argument("AST lane budget");
    const auto lanes=std::min<std::size_t>({count,std::max(1u,requested),budget/laneBytes});
    if(lanes==1) {
        auto process=factory();
        for(std::size_t i=0;i<count;++i)process(i);
        return;
    }
    alignas(64) std::atomic<std::size_t> cursor{0};
    std::exception_ptr failure;
    std::mutex lock;
    auto run=[&] {
        try {
            auto process=factory();
            for(;;) {
                auto i=cursor.fetch_add(1,std::memory_order_relaxed);
                if(i>=count)break;
                process(i);
            }
        } catch(...) {
            cursor.store(count,std::memory_order_relaxed);
            std::lock_guard guard(lock);
            if(!failure)failure=std::current_exception();
        }
    };
    {
        std::vector<std::thread> pool;
        struct Join {
            std::vector<std::thread>& pool;
            ~Join(){for(auto& worker:pool)worker.join();}
        } join{pool};
        pool.reserve(lanes-1);
        try {
            for(std::size_t i=1;i<lanes;++i)pool.emplace_back(run);
        } catch(const std::system_error&) {
            // Remaining lanes share the same cursor.
        }
        run();
    }
    if(failure)std::rethrow_exception(failure);
}
} // namespace fw3::ast::io
