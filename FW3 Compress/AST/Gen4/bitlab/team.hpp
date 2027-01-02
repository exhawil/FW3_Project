#pragma once
#include "parallel.hpp"
#include <condition_variable>
#include <functional>
namespace g4 {
// All threads finish a wave before its workspace can be reused.
class Team {
    std::mutex lock;
    std::condition_variable start,done;
    std::atomic<u32> cursor{0};
    std::exception_ptr error;
    std::function<void(u32)> fn;
    u32 count=0,pending=0;
    u64 serial=0;
    bool stop=false;
    std::vector<std::jthread> pool;
    void process() {
        try {
            for(;;) {
                const u32 i=cursor.fetch_add(1,std::memory_order_relaxed);
                if(i>=count) break;
                fn(i);
            }
        } catch(...) {
            std::lock_guard guard(lock);
            error=std::current_exception();
            cursor=count;
        }
    }
    void worker() {
        u64 batch=0;
        std::unique_lock guard(lock);
        for(;;) {
            start.wait(guard,[&]{return stop || serial!=batch;});
            if(stop) break;
            batch=serial;
            guard.unlock();process();guard.lock();
            if(!--pending) done.notify_one();
        }
    }
    void close() {
        {std::lock_guard guard(lock);stop=true;}
        start.notify_all();
        pool.clear();
    }
public:
    explicit Team(u32 workers) {
        require(workers && workers<=128);
        try {
            for(u32 i=1;i<workers;++i) pool.emplace_back([this] {worker();});
        } catch(...) {close();throw;}
    }
    ~Team() {close();}
    template<class F> void work(u32 n,F body) {
        if(n<=1 || pool.empty()) {
            for(u32 i=0;i<n;++i) body(i);
            return;
        }
        {
            std::lock_guard guard(lock);
            fn=std::move(body);
            count=n;pending=u32(pool.size());cursor=0;error={};++serial;
        }
        start.notify_all();
        process();
        std::unique_lock guard(lock);
        done.wait(guard,[&]{return !pending;});
        fn={};
        if(error) std::rethrow_exception(error);
    }
};
} // namespace g4
