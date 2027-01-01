// In-memory diagnostic. Time the archive scheduler and record codec together.
// Alternate both parsers in a single binary, keeping the input and boundaries fixed.
#include "../../AST/Gen2/src/ast/codec.hpp"
#include "../ast-scheduling/resident_order.hpp"
#include <string_view>
#include <chrono>
#include <fstream>
#include <vector>

extern "C" {
#include "compress/zstd_double_fast.h"
decltype(ZSTD_compressBlock_doubleFast) ast_candidate,ast_control;
}
using Clock=std::chrono::steady_clock;
using Buffer=std::vector<Byte>;
static bool candidate;
static thread_local size_t compactBytes;
extern "C" size_t ast_compact_prefix(ZSTD_MatchState_t* ms,SeqStore_t* seq,U32* rep,
                                     const void* src,size_t n) {
    const auto& p=ms->cParams;
    if(n>=16 && p.hashLog==15 && p.minMatch==6 && p.chainLog==13)compactBytes+=n;
    return (candidate?ast_candidate:ast_control)(ms,seq,rep,src,n);
}

struct alignas(64) Timing {
    unsigned worker;
    size_t compact,length;
    uint64_t digest;
    double launched,ready,start,finish;
};

static void compare(const Buffer& input,size_t unit,unsigned workers,int trials,bool schedule=false) {
    const auto count=1+(input.size()-1)/unit;
    const auto cap=unit+65536;
    std::vector<Buffer> reference(count);
    std::vector<uint64_t> hashes(count);
    std::vector<Timing> times(count);
    std::vector<Buffer> frames(count);
    for(auto& frame:frames)frame.resize(cap);
    auto chunk=[&](size_t i){return io::View(input).subspan(i*unit,std::min(unit,input.size()-i*unit));};
    Decoder decoder;
    Buffer restored(unit);
    for(int t=0;t<=trials;++t)for(unsigned slot=0;slot<2;++slot) {
        const bool variant=(t+slot)%2;
        candidate=schedule || variant;
        std::atomic<unsigned> lane{};
        const auto origin=Clock::now();
        auto now=[&]{return std::chrono::duration<double,std::milli>(Clock::now()-origin).count();};
        std::vector<size_t> order;
        if(schedule && variant)order=io::research::residentOrder(count,workers,chunk);
        const double planning=now();
        io::dispatch(count,workers,1,workers,[&] {
            const double launch=now();
            const unsigned id=lane.fetch_add(1,std::memory_order_relaxed);
            auto enc=std::make_unique<Encoder>();
            return [&,id,launch,ready=now(),enc=std::move(enc)](size_t i) {
                if(!order.empty())i=order[i];
                compactBytes=0;
                const auto start=now();
                const auto [len,hash]=(*enc)(chunk(i),0,frames[i]);
                times[i]={id,compactBytes,len,hash,launch,ready,start,now()};
            };
        });
        const double elapsed=now();
        for(size_t i=0;i<count;++i) {
            const auto& r=times[i];
            require(r.length && r.length<=cap);
            const auto data=io::View(frames[i]).first(r.length);
            if(!t && !slot) {
                reference[i].assign(data.begin(),data.end());
                hashes[i]=r.digest;
            } else {
                require(r.digest==hashes[i] && std::equal(data.begin(),data.end(),
                        reference[i].begin(),reference[i].end()));
            }
            if(!t) {
                auto dst=io::Data(restored).first(chunk(i).size());
                decoder(dst,0,data,r.digest);
                require(std::equal(dst.begin(),dst.end(),chunk(i).begin()));
            }
            std::printf("%zu,%u,%d,%d,%zu,%u,%.5f,%.5f,%.5f,%.5f,%.5f,%zu,%zu,%.6f\n",
                        unit,workers,t,int(variant),i,r.worker,r.launched,r.ready,r.start,
                        r.finish,elapsed,r.compact,r.length+8,planning);
        }
    }
}

int main(int argc,char** argv) try {
    const bool schedule=argc==3 && std::string_view(argv[2])=="--schedule";
    if(argc!=2 && !schedule) {
        std::fputs("Usage: ast_dispatch_probe input [--schedule]\n",stderr);
        return 1;
    }
    std::ifstream f(argv[1],std::ios::binary|std::ios::ate);
    if(!f || f.tellg()<=0 || f.tellg()>512*1024*1024)return 2;
    Buffer input(static_cast<size_t>(f.tellg()));
    if(!f.seekg(0).read(reinterpret_cast<char*>(input.data()),input.size()))return 3;
    std::puts("unit,workers,trial,variant,id,worker,launch,ready,start,finish,elapsed,compact,bytes,planning_ms");
    if(schedule) {
        compare(input,8*eng::limit,20,10,true);
        return 0;
    }
    for(size_t unit:{4*eng::limit,8*eng::limit}) {
        compare(input,unit,1,4);
        compare(input,unit,20,10);
    }
} catch(const std::exception& e) {
    std::fprintf(stderr,"%s\n",e.what());
    return 4;
}
