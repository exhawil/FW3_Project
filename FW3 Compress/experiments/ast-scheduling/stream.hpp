#pragma once
#include "dispatch.hpp"
#include <condition_variable>
#include <deque>

namespace fw3::ast::io {
// Experimental fixed-pool pipeline. A queue transfers ownership of a slot,
// never a copy of its bytes. Stop and join every stage on the first error.
template<class... Stages>
void stream(std::size_t count,std::size_t capacity,Stages... stages) {
    if(!capacity || ((stages.first==0)||...))throw std::invalid_argument("empty stage");
    constexpr auto n=sizeof...(Stages);
    struct Queue {
        std::deque<std::size_t> slots;
        std::condition_variable ready;
        std::size_t next=0;
    } queues[n];
    for(std::size_t i=0;i<capacity;++i)queues[0].slots.push_back(i);
    std::exception_ptr error;
    std::mutex guard;
    auto stop=[&] {
        std::lock_guard lock(guard);
        if(!error)error=std::current_exception();
        for(auto& q:queues)q.ready.notify_all();
    };
    std::vector<std::thread> pool;
    auto launch=[&](auto& stage,std::size_t id) {
        auto worker=[&,id] {
            try {
                auto process=stage.second();
                auto& input=queues[id];
                auto& output=queues[(id+1)%n];
                for(;;) {
                    std::unique_lock lock(guard);
                    if(error || input.next==count)return;
                    auto ticket=input.next++;
                    input.ready.wait(lock,[&]{return error || !input.slots.empty();});
                    if(error)return;
                    auto slot=input.slots.front();
                    input.slots.pop_front();
                    lock.unlock();
                    process(slot,ticket);
                    lock.lock();
                    output.slots.push_back(slot);
                    lock.unlock();
                    output.ready.notify_one();
                }
            } catch(...) {stop();}
        };
        for(unsigned i=0;i<stage.first;++i) {
            if(id==n-1 && i+1==stage.first)worker();
            else pool.emplace_back(worker);
        }
    };
    std::size_t id=0;
    try {(launch(stages,id++),...);}catch(...){stop();}
    for(auto& worker:pool)worker.join();
    if(error)std::rethrow_exception(error);
}
}

