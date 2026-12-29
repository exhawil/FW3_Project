#pragma once
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <stop_token>

namespace edit {
// Each row has a single writer. The caller drains the queue too, so nested
// thread-pool jobs can always make progress without waiting for a free worker.
template<int chunk=8,unsigned maxWorkers=6,class Row>
bool parallel_rows(int first,int end,size_t pixels,const std::stop_token& stop,const Row& row) {
    const unsigned batches=unsigned(pixels/(256*1024));
    unsigned workers=batches>1?std::min({batches,maxWorkers,unsigned(GetActiveProcessorCount(ALL_PROCESSOR_GROUPS))}):1;
    if(workers<2||end-first<4*chunk) {
        for(int y=first;y<end;++y) {
            if(stop.stop_requested()) return false;
            row(y);
        }
        return !stop.stop_requested();
    }
    struct Queue {
        std::atomic<int> next;
        int end;
        const std::stop_token& stop;
        const Row& row;
        void drain() noexcept {
            for(;;) {
                const int begin=next.fetch_add(chunk,std::memory_order_relaxed);
                if(begin>=end) return;
                for(int y=begin;y<std::min(begin+chunk,end);++y) {
                    if(stop.stop_requested()) return;
                    row(y);
                }
            }
        }
        static void CALLBACK run(PTP_CALLBACK_INSTANCE,void* data,PTP_WORK) {
            static_cast<Queue*>(data)->drain();
        }
    } queue{first,end,stop,row};
    auto work=CreateThreadpoolWork(Queue::run,&queue,nullptr);
    if(work) for(unsigned i=1;i<workers;++i) SubmitThreadpoolWork(work);
    queue.drain();
    if(work) {
        WaitForThreadpoolWorkCallbacks(work,TRUE);
        CloseThreadpoolWork(work);
    }
    return !stop.stop_requested();
}
}
