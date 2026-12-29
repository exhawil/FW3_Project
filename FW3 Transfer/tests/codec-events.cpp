#include "../Android/codec_events.hpp"
#include <windows.h>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <semaphore>
#include <thread>

using namespace std::chrono_literals;
using fw3::android::CodecEvents;
void check(bool ok){if(!ok)std::abort();}

int main(){
    CodecEvents events;
    constexpr int count=100000;
    std::counting_semaphore<16> available(16);
    std::binary_semaphore started(0),finished(0);
    std::jthread output([&]{
        started.release();
        CodecEvents::Output buffer{};
        for(int i=0;i<count;++i){
            check(events.wait_output(buffer));
            check(buffer.index==i%16 && buffer.pts==int64_t(i)+1 && buffer.flags==unsigned(i%2));
            available.release();
        }
        finished.release();
        check(!events.wait_output(buffer));
    });
    started.acquire();
    std::this_thread::sleep_for(40ms);
    ULONG64 start{},end{};
    check(QueryThreadCycleTime(output.native_handle(), &start));
    std::this_thread::sleep_for(500ms);
    check(QueryThreadCycleTime(output.native_handle(), &end));
    std::printf("idle output thread cycles over 500 ms: %llu\n",end-start);
    for(int i=0;i<count;++i){
        check(available.try_acquire_for(2s));
        events.input(i%16);
        check(events.wait_input()==i%16);
        events.output({i%16,unsigned(i%2),int64_t(i)+1});
    }
    check(finished.try_acquire_for(2s));
    events.close();
    output.join();
    check(events.wait_input()==-1);
    std::puts("PASS 100000 slot pairs, output order, timestamps and shutdown");
    CodecEvents error;
    std::jthread blocked([&]{
        started.release();
        check(error.wait_input()==-1);
    });
    started.acquire();
    error.close();
    error.close();
    blocked.join();
    CodecEvents overflow;
    for(int i=0;i<65;++i)overflow.output({i,0,1});
    CodecEvents::Output packet{};
    check(!overflow.wait_output(packet)&&overflow.wait_input()==-1);
    CodecEvents timeout;
    auto before=std::chrono::steady_clock::now();
    check(timeout.wait_input()==-1 && std::chrono::steady_clock::now()-before>=55ms);
    std::puts("PASS error shutdown, slot overflow and bounded input timeout");
}
