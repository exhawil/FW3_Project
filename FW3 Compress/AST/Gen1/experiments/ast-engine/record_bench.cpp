// Isolate multi-block record integrity work from preprocessing and disk I/O.
#include "engine.hpp"
#include <algorithm>
#include <atomic>
#include <barrier>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <string_view>
#include <thread>
#include <vector>

using namespace fw3::ast::engine;
namespace {
constexpr unsigned count=40,blocks=8,trials=8;
constexpr size_t bytes=blocks*limit,capacity=blocks*(limit+header);
struct Record {
    std::vector<Byte> raw=std::vector<Byte>(bytes);
    std::vector<Byte> frames=std::vector<Byte>(capacity);
    std::uint64_t expected{};
    void process(Engine& engine,bool encode,bool shared,Output restored,unsigned mask) {
        RecordDigest digest(encode ? Input(raw) : Input(restored));
        for(size_t j=0;j<blocks;++j) {
            auto frame=Output(frames).subspan(j*(limit+header),limit+header);
            const bool skip=(mask>>j)&1u;
            auto state=!skip && (shared||mask)?&digest:nullptr;
            const auto result=encode?
                engine.encode(Recipe::store,Input(raw).subspan(j*limit,limit),frame,nullptr,{},state):
                engine.decode(frame,restored.subspan(j*limit,limit),state);
            if(!result || result.bytes!=(encode?limit+header:limit))std::abort();
            if(skip && shared)
                digest.includeCompleted((encode?Input(raw):Input(restored)).subspan(j*limit,limit));
        }
        const auto actual=shared||mask?digest.finish():Engine::digest(encode?Input(raw):Input(restored));
        if(actual!=expected)std::abort();
    }
};
}

int main(int argc,char** argv) {
    // A decimal bit mask simulates blocks handled outside the paired digest.
    // Without it, compare the original standalone and paired digest paths.
    unsigned mask=0;
    if(argc>2)return 1;
    if(argc==2) {
        const std::string_view arg(argv[1]);
        auto [end,error]=std::from_chars(arg.data(),arg.data()+arg.size(),mask);
        if(error!=std::errc{} || end!=arg.data()+arg.size() || mask>=(1u<<blocks))return 1;
    }
    std::mt19937 rng(217);
    std::vector<Record> records(count);
    for(auto& record:records) {
        for(auto& x:record.raw)x=Byte(rng());
        record.expected=Engine::digest(record.raw);
    }
    std::puts("workers,encode,trial,shared,ms");
    for(unsigned workers:{1,20}) {
        std::atomic<unsigned> next;
        std::barrier sync(workers+1);
        bool shared=false;
        std::vector<std::jthread> pool;
        for(unsigned i=0;i<workers;++i)pool.emplace_back([&] {
            Engine engine;
            std::vector<Byte> dst(bytes);
            for(bool encode:{true,false})for(unsigned t=0;t<=trials;++t)for(int k=0;k<2;++k) {
                sync.arrive_and_wait();
                for(unsigned j;(j=next.fetch_add(1,std::memory_order_relaxed))<count;) {
                    records[j].process(engine,encode,shared,dst,mask);
                    if(!t && !encode && records[j].raw!=dst)std::abort();
                }
                sync.arrive_and_wait();
            }
        });
        for(bool encode:{true,false})for(unsigned t=0;t<=trials;++t)for(int k=0;k<2;++k) {
            next=0;
            shared=(t+k)%2;
            auto start=std::chrono::steady_clock::now();
            sync.arrive_and_wait();
            sync.arrive_and_wait();
            const auto ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
            if(t)std::printf("%u,%d,%u,%d,%.3f\n",workers,encode,t,shared,ms);
        }
    }
}
