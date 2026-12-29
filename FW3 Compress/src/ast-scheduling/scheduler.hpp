#pragma once
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <exception>
#include <mutex>
#include <thread>
#include <vector>

namespace fw3::ast::scheduling {
using std::size_t;

inline unsigned extraction_workers(unsigned requested, size_t jobs, size_t fresh, size_t parents) {
    return jobs>=512 && fresh==jobs && parents>=8 ? std::min(12u,requested) : 0;
}
template<class Worker>
static void run_file_workers(unsigned requested, size_t jobs, Worker& worker) {
    if (!jobs) return;
    if(jobs==1 || requested<=1){worker();return;}
    const size_t count=std::min<size_t>(jobs,std::clamp(requested,1u,64u));
    std::vector<std::jthread> pool;
    pool.reserve(count-1);
    try {
        for(size_t i=1;i<count;++i) pool.emplace_back(worker);
    } catch(const std::system_error&) {
        // The current thread and any started workers can drain the same queue.
    }
    worker();
    for(auto& thread:pool) thread.join();
}

// Calibration jobs are real extractions. The queue cursor can pass stop
// when several workers drain a batch. Reset it only after joining them.
template<class Worker,class Cancel>
void extract_files(unsigned threads,bool automatic,size_t jobs,bool small,
                   size_t fresh,size_t parents,std::atomic<size_t>& next,
                   size_t& stop,Worker& worker,Cancel cancel) {
    unsigned workers=threads;
    if(automatic && jobs>=512 && small) {
        if(auto n=extraction_workers(threads,jobs,fresh,parents))workers=n;
        else {
            double fastest=0;
            for(unsigned width:{1u,2u,4u,8u}) {
                if(width>threads || cancel())break;
                stop=next.load()+64;
                auto begin=std::chrono::steady_clock::now();
                run_file_workers(width,64,worker);
                double elapsed=std::chrono::duration<double>(std::chrono::steady_clock::now()-begin).count();
                next.store(stop);
                if(!fastest || elapsed<fastest){fastest=elapsed;workers=width;}
            }
            stop=jobs;
        }
    }
    if(!cancel())run_file_workers(workers,jobs-std::min(next.load(),jobs),worker);
}

namespace detail {
    enum State : unsigned {empty,ready,stopped};
    struct alignas(64) Slot {
        std::atomic<State> state{empty};
        bool transfer(State from, State to) {
            if(!state.compare_exchange_strong(from,to))return false;
            state.notify_one();
            return true;
        }
    };
}
// One producer per slot, one ordered consumer. Never overwrite a stop signal.
template<class Prepare, class Consume>
void ordered_blocks(size_t count, size_t lanes, Prepare prepare, Consume consume) {
    if(!count)return;
    lanes=std::clamp(lanes,size_t(1),count);
    if(lanes==1) {
        for(size_t i=0;i<count;++i){prepare(i,0);consume(i,0);}
        return;
    }
    using namespace detail;
    std::vector<Slot> slots(lanes);
    std::mutex lock;
    std::exception_ptr failure;
    auto abortAll=[&] {
        std::lock_guard guard(lock);
        if(failure)return;
        failure=std::current_exception();
        for(auto& slot:slots) {
            slot.state.store(stopped);
            slot.state.notify_all();
        }
    };
    auto produce=[&](size_t lane) {
        auto& slot=slots[lane];
        try {
            for(size_t i=lane;i<count;i+=lanes) {
                slot.state.wait(ready);
                if(slot.state.load()==stopped)return;
                prepare(i,lane);
                if(!slot.transfer(empty,ready))return;
            }
        } catch(...) { abortAll(); }
    };
    std::vector<std::thread> workers;
    workers.reserve(lanes);
    try {
        for(size_t j=0;j<lanes;++j)workers.emplace_back(produce,j);
        for(size_t i=0;i<count;++i) {
            const auto j=i%lanes;
            auto& slot=slots[j];
            slot.state.wait(empty);
            if(slot.state.load()==stopped)break;
            consume(i,j);
            if(!slot.transfer(ready,empty))break;
        }
    } catch(...) { abortAll(); }
    for(auto& worker:workers)worker.join();
    if(failure)std::rethrow_exception(failure);
}
} // namespace fw3::ast::scheduling
