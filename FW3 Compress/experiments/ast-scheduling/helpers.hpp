#pragma once
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <span>
#include <cstddef>
#include <thread>
#include <vector>

namespace fw3::ast::io {
// A batch has a single owner. Both enlistment and the last completion
// happen under the team's lock, so the waiter can live on the stack.
struct CompletionBatch {
    std::condition_variable ready;
    std::size_t pending=0;
};
// Retired lanes lend their existing context to the remaining owners. Jobs
// never wait for an unstarted worker, including after a thread launch failure.
template<class Job>
class Helpers {
    std::mutex lock;
    std::size_t owners=0;
    struct Lane {
        typename Job::Context& context;
        std::condition_variable ready;
        Job* task=nullptr;
        Lane* next=nullptr;
        bool stopped=false;
    };
    std::atomic<Lane*> idle{nullptr};
    std::atomic<unsigned> spare;
    std::vector<std::thread> extra;
    void start() {
        const auto n=spare.exchange(0);
        if(!n)return;
        try {
            extra.reserve(n);
            for(unsigned i=0;i<n;++i)extra.emplace_back([this] {
                try {
                    typename Job::Worker worker;
                    serve(worker.context());
                } catch(const std::bad_alloc&) {
                    // No work was promised to a lane that failed to start.
                }
            });
        } catch(const std::system_error&) {
            // The remaining frames can always run on the owning lane.
        } catch(const std::bad_alloc&) {}
    }
public:
    explicit Helpers(unsigned additional=0):spare(additional) {}
    ~Helpers() {for(auto& thread:extra)thread.join();}
    void join() {
        std::lock_guard guard(lock);
        ++owners;
    }
    void retire(typename Job::Context context,bool assist=true) noexcept {
        serve(context,true,assist);
    }
private:
    void serve(typename Job::Context context,bool owner=false,bool assist=true) noexcept {
        Lane lane{context};
        std::unique_lock guard(lock);
        if(owner && !--owners) {
            for(auto p=idle.exchange(nullptr);p;p=p->next) {
                p->stopped=true;
                p->ready.notify_one();
            }
            return;
        }
        while(assist && owners) {
            lane.next=idle.exchange(&lane);
            lane.ready.wait(guard,[&]{return lane.task || lane.stopped;});
            if(!lane.task)return;
            auto job=lane.task;
            lane.task=nullptr;
            guard.unlock();
            static_assert(noexcept(job->run(context)));
            job->run(context);
            guard.lock();
            job->done=true;
            if(auto* batch=job->batch) {
                job->batch=nullptr;
                if(!--batch->pending)batch->ready.notify_one();
            }
        }
    }
public:
    bool offer(Job& job) {
        if(spare.load(std::memory_order_relaxed))start();
        if(!idle.load(std::memory_order_relaxed))return false;
        std::lock_guard guard(lock);
        auto lane=idle.load(std::memory_order_relaxed);
        if(!lane)return false;
        static_assert(noexcept(job.prepare(lane->context)));
        idle.store(lane->next);
        job.prepare(lane->context);
        lane->task=&job;
        lane->ready.notify_one();
        return true;
    }
    void wait(std::span<Job> jobs,CompletionBatch& batch) noexcept {
        if(jobs.empty())return;
        std::unique_lock guard(lock);
        while(!jobs.empty() && jobs.front().done)jobs=jobs.subspan(1);
        if(jobs.empty())return;
        for(auto& job:jobs)if(!job.done) {
            job.batch=&batch;
            ++batch.pending;
        }
        batch.ready.wait(guard,[&]{return !batch.pending;});
    }
};
} // namespace fw3::ast::io
