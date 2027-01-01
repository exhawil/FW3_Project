#pragma once
#include "placement.hpp"
#include <algorithm>
#include <atomic>
#include <cstddef>
#include <exception>
#include <mutex>
#include <thread>
#include <stdexcept>
#include <vector>

namespace fw3::ast::io {
// Start with a small group when the archive writer may be the bottleneck.
// The launcher sleeps until the first expensive record or queue exhaustion.
class Ramp {
    enum class State {initial,expand,sparse,finished};
    std::atomic<State> state{State::initial};
    void signal(State next) noexcept {
        auto expected=State::initial;
        if(state.compare_exchange_strong(expected,next))state.notify_one();
    }
public:
    static constexpr unsigned initial=4;
    bool pending() const noexcept {return state.load(std::memory_order_relaxed)==State::initial;}
    bool borrowStored() const noexcept {
        const auto s=state.load(std::memory_order_relaxed);
        return s==State::initial || s==State::sparse;
    }
    // A single atypical frame is a poor predictor for a whole record.
    // Expand early only when search work also reduces writer traffic.
    void encoded(bool searched,std::size_t raw,std::size_t stored) noexcept {
        if(searched && raw>=2*1024*1024 && stored<raw-raw/4 && pending())expand();
    }
    void expand() noexcept {signal(State::expand);}
    void expandSparse() noexcept {signal(State::sparse);}
    void finish() noexcept {signal(State::finished);}
    bool wait() const noexcept {
        state.wait(State::initial);
        return state.load()!=State::finished;
    }
};

// A lane owns one codec context and its buffers for the entire transfer.
// On the first failure, stop issuing files and drain outstanding calls before
// the caller releases the archive handle or publishes the output directory.
template<class Factory>
void dispatch(std::size_t count,unsigned requested,std::size_t laneBytes,
              std::size_t budget,Factory factory,Ramp* ramp=nullptr,bool codec=false) {
    if(!count)return;
    if(!laneBytes || budget<laneBytes)throw std::invalid_argument("AST lane budget");
    const auto lanes=std::min<std::size_t>({count,std::max(1u,requested),budget/laneBytes});
    const Placement placement(codec);
    if(lanes==1) {
        Placement::Scope scope(placement,0);
        auto process=factory();
        for(std::size_t i=0;i<count;++i)process(i);
        return;
    }
    alignas(64) std::atomic<std::size_t> cursor{0};
    std::exception_ptr failure;
    std::mutex lock;
    auto run=[&](std::size_t slot) {
        try {
            Placement::Scope scope(placement,slot);
            auto process=factory();
            for(;;) {
                auto i=cursor.fetch_add(1,std::memory_order_relaxed);
                if(i>=count) {
                    if(ramp)ramp->finish();
                    break;
                }
                process(i);
            }
        } catch(...) {
            cursor.store(count,std::memory_order_relaxed);
            if(ramp)ramp->finish();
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
            for(std::size_t i=1;i<lanes;++i) {
                pool.emplace_back(run,i);
                if(ramp && i==Ramp::initial && !ramp->wait())break;
            }
        } catch(const std::system_error&) {
            // Remaining lanes share the same cursor.
        }
        if(!ramp || cursor.load(std::memory_order_relaxed)<count)run(0);
    }
    if(failure)std::rethrow_exception(failure);
}
} // namespace fw3::ast::io
