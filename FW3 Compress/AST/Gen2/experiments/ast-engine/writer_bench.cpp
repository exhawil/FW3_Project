// Compare ordinary static builds. Link the same object against each pair of
// engine / codec libraries. Only the first run writes the comparison file.
#include "engine.hpp"
#include <algorithm>
#include <atomic>
#include <barrier>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <random>
#include <string_view>
#include <thread>
#include <vector>

using namespace fw3::ast::engine;
using Buffer=std::vector<Byte>;
static void check(bool ok) {
    if(!ok) { std::fprintf(stderr,"writer comparison failed\n"); std::abort(); }
}

static void generate(Buffer& data,unsigned pattern,std::mt19937& rng) {
    Buffer dictionary(512*96);
    for(auto& b:dictionary)b=pattern==0?Byte('a'+rng()%26):Byte(rng());
    size_t pos=0;
    while(pos<data.size()) {
        const auto word=rng()%512;
        const size_t run=pattern==0?16+word%80:pattern==1?5+word%16:pattern==2?3+word%7:257+word%1024;
        const size_t unique=rng()%(pattern==0?7:pattern==1?12:pattern==2?32:4);
        for(size_t j=0;j<run && pos<data.size();++j)data[pos++]=dictionary[word*96+j%96];
        for(size_t j=0;j<unique && pos<data.size();++j)data[pos++]=Byte(rng());
    }
}

int main(int argc,char** argv) {
    const bool scaling=argc==4 && std::string_view(argv[3])=="--scaling";
    const bool literals=argc==4 && std::string_view(argv[3])=="--literals";
    const bool dynamic=scaling || literals || (argc==4 && std::string_view(argv[3])=="--dynamic");
    if(argc!=3 && !dynamic)return 2;
    bool write=std::string_view(argv[1])=="--write";
    if(!write && std::string_view(argv[1])!="--compare")return 2;
    std::fstream stream(argv[2],std::ios::binary|(write?std::ios::out|std::ios::trunc:std::ios::in));
    check(bool(stream));
    constexpr unsigned count=80;
    std::mt19937 rng(791733);
    Buffer reference(limit+header),decoded(limit);
    Engine decoder;
    constexpr Recipe recipes[]={Recipe::compact,Recipe::fast_code,Recipe::balanced,Recipe::entropy};
    using Clock=std::chrono::steady_clock;
    struct alignas(64) WorkerStats {
        Clock::time_point begin,end;
        unsigned blocks;
    };
    std::puts("pattern,workers,trial,bytes,ms,min_blocks,max_blocks,start_spread_ms,finish_spread_ms,mean_outside_worker_ms");
    for(unsigned p=0;p<4;++p) {
        std::vector<Buffer> input(count,Buffer(limit)),frames(count,Buffer(limit+header));
        std::vector<Result> results(count);
        for(auto& block:input) {
            if(!literals)generate(block,p,rng);
            else {
                constexpr unsigned alphabet[]{32,95,128,192};
                for(auto& b:block) {
                    auto v=rng();
                    b=Byte(p>=2 && (v>>30)==0 ? v%16 : v%alphabet[p]);
                }
            }
        }
        constexpr unsigned normal[]={1,20},sweep[]={1,8,12,16,20,20,16,12,8};
        const auto widths=scaling?std::span<const unsigned>(sweep):std::span<const unsigned>(normal);
        for(unsigned workers:widths) {
            std::vector<WorkerStats> stats(workers);
            alignas(64) std::atomic<unsigned> next{0};
            std::barrier sync(workers+1);
            std::vector<std::jthread> threads;
            for(unsigned w=0;w<workers;++w)threads.emplace_back([&,w] {
                Engine encoder;
                for(unsigned trial=0;trial<=3;++trial) {
                    sync.arrive_and_wait();
                    const auto begin=Clock::now();
                    unsigned blocks=0;
                    auto encode=[&](unsigned i) {
                        results[i]=encoder.encode(recipes[p],input[i],frames[i]);
                        ++blocks;
                    };
                    if(dynamic && workers>1) {
                        for(;;) {
                            unsigned i=next.fetch_add(1,std::memory_order_relaxed);
                            if(i>=count)break;
                            encode(i);
                        }
                    } else {
                        for(unsigned i=w;i<count;i+=workers)encode(i);
                    }
                    stats[w]={begin,Clock::now(),blocks};
                    sync.arrive_and_wait();
                }
            });
            for(unsigned trial=0;trial<=3;++trial) {
                next.store(0,std::memory_order_relaxed);
                auto start=Clock::now();
                sync.arrive_and_wait();
                sync.arrive_and_wait();
                const auto elapsed=Clock::now()-start;
                const auto ms=[](auto t){return std::chrono::duration<double,std::milli>(t).count();};
                unsigned low=count,high=0,total=0;
                auto first=stats.front().begin,last=first;
                auto earliest=stats.front().end,latest=earliest;
                double active=0;
                for(auto s:stats) {
                    low=std::min(low,s.blocks);
                    high=std::max(high,s.blocks);
                    total+=s.blocks;
                    first=std::min(first,s.begin);
                    last=std::max(last,s.begin);
                    earliest=std::min(earliest,s.end);
                    latest=std::max(latest,s.end);
                    active+=ms(s.end-s.begin);
                }
                check(total==count);
                size_t bytes=0;
                for(unsigned i=0;i<count;++i) {
                    const auto r=results[i];
                    check(bool(r) && r.method==Method::zstd && r.bytes<=frames[i].size());
                    bytes+=r.bytes;
                    if(!trial && workers==1) {
                        auto ptr=reinterpret_cast<char*>(frames[i].data());
                        if(write)stream.write(ptr,r.bytes);
                        else {
                            stream.read(reinterpret_cast<char*>(reference.data()),r.bytes);
                            check(std::equal(reference.begin(),reference.begin()+r.bytes,frames[i].begin()));
                        }
                        check(bool(stream));
                    }
                    auto d=decoder.decode(Input(frames[i]).first(r.bytes),decoded);
                    check(d && d.bytes==limit && decoded==input[i]);
                }
                if(trial)std::printf("%u,%u,%u,%zu,%.4f,%u,%u,%.4f,%.4f,%.4f\n",
                    p,workers,trial,bytes,ms(elapsed),low,high,ms(last-first),
                    ms(latest-earliest),ms(elapsed)-active/workers);
            }
        }
    }
    if(!write)check(stream.peek()==EOF && !stream.bad());
    else {stream.close();check(bool(stream));}
    return 0;
}
