#include "engine.hpp"
#include "prefix_profile.hpp"
#include <algorithm>
#include <atomic>
#include <barrier>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <thread>
#include <vector>
using namespace fw3::ast::engine;
using Buffer = std::vector<Byte>;
#ifdef AST_MATCH_LAB
#include "finder.hpp"
constexpr unsigned batchMiB = 80;
#else
#ifdef AST_COMPACT_TEST
extern "C" {
#include "compress/zstd_double_fast.h"
decltype(ZSTD_compressBlock_doubleFast) ast_candidate, ast_control;
}
constexpr unsigned batchMiB=32;
#else
extern "C" {
#include "compress/zstd_fast.h"
decltype(ZSTD_compressBlock_fast) ast_candidate;
}
constexpr unsigned batchMiB = 48;
#endif
// Only the controller writes these flags, between worker barriers.
static bool selected, warmup;
static std::atomic<unsigned> hits{};
#ifdef AST_COMPACT_TEST
extern "C" size_t ast_compact_prefix(ZSTD_MatchState_t* ms,SeqStore_t* seq,U32* rep,
                                     const void* src,size_t n) {
    if(warmup && fw3::ast::engine::detail::compactProfile(ms->cParams,n))
        ++hits;
    return (selected?ast_candidate:ast_control)(ms,seq,rep,src,n);
}
#else
extern "C" size_t ast_prefix_pair(ZSTD_MatchState_t *ms, SeqStore_t *seq, U32 *rep,
                                  const void *src, size_t n) {
    if (warmup && fw3::ast::engine::detail::pairedProfile(ms->cParams,n))
        ++hits;
    return (selected ? ast_candidate : ZSTD_compressBlock_fast)(ms, seq, rep, src, n);
}
#endif
#endif
#ifdef AST_COMPACT_TEST
int main(int argc,char** argv) {
    const bool controlOnly=argc==3 && std::strcmp(argv[2],"--control")==0;
    if(argc>2 && !controlOnly)return 1;
    const unsigned patterns=argc>=2?7:4;
#else
int main() {
    constexpr unsigned patterns=4;
#endif
    constexpr int trials = 8;
    std::mt19937 rng(12821);
    std::puts("pattern,workers,trial,variant,bytes,ms");
    for (unsigned pattern = 0; pattern < patterns; ++pattern) {
        constexpr unsigned n = limit;
        const unsigned count = (batchMiB << 20) / n;
#ifdef AST_MATCH_LAB
        const auto recipe = pattern % 2 ? Recipe::fast_code : Recipe::compact;
#elif defined(AST_COMPACT_TEST)
        const auto recipe = Recipe::compact;
#else
        const auto recipe = Recipe::fast_code;
#endif
        Buffer input(count * n), reference(count * (n + header)), decoded(n);
        Buffer dict(512 * 96);
        for (auto &b : dict)
            b = Byte(rng());
        for (size_t pos = 0; pos < input.size();) {
            unsigned key = rng() % 512, run = pattern == 0   ? 16 + key % 80
                                              : pattern == 1 ? 5 + key % 16
                                              : pattern == 2 ? 3 + key % 7
                                                             : 257 + key % 1024;
            unsigned unique = rng() % (pattern == 0 ? 7 : pattern == 1 ? 12 : pattern == 2 ? 32 : 4);
            for (unsigned j = 0; j < run && pos < input.size(); j++)
                input[pos++] = dict[key * 96 + j % 96];
            for (unsigned j = 0; j < unique && pos < input.size(); j++)
                input[pos++] = Byte(rng());
        }
#ifdef AST_COMPACT_TEST
        if(pattern>=5) {
            const size_t group=pattern==5?8192:131072;
            for(size_t i=0;i<input.size();i++)input[i]=Byte(i%group<251?rng():input[i-251]);
        }
        if(pattern==4) {
            auto file=std::fopen(argv[1],"rb");
            if(!file)return 2;
            const auto bytes=std::fread(input.data(),1,input.size(),file);
            std::fclose(file);
            if(bytes!=input.size())return 3;
        }
#endif
        for (unsigned w : {1, 20}) {
            // Keep the same 32 MiB input and give each parallel job its own output.
            // A single pass only gives 20 workers 32 jobs, making the tail dominate.
#ifdef AST_COMPACT_TEST
            const unsigned passes = w > 1 ? 10 : (pattern == 3 || pattern >= 5 ? 4 : 1);
            const unsigned jobs = count * passes;
            std::fprintf(stderr,"pattern=%u workers=%u jobs=%u bytes=%zu control=%d\n",
                         pattern,w,jobs,size_t(jobs)*n,int(controlOnly));
#elif !defined(AST_MATCH_LAB)
            const unsigned jobs = count * (w > 1 ? 6 : 1);
#else
            const unsigned jobs = count;
#endif
            Buffer encoded(jobs * (n + header));
            std::vector<Result> results(jobs);
            std::atomic<unsigned> next;
            std::barrier sync(w + 1);
            std::vector<std::jthread> pool;
            for (unsigned j = 0; j < w; ++j)
                pool.emplace_back([&] {
                    Engine enc;
                    for (int r = 0; r < 2 * (trials + 1); ++r) {
                        sync.arrive_and_wait();
                        for (unsigned id; (id = next.fetch_add(1, std::memory_order_relaxed)) < jobs;)
                            results[id] =
                                enc.encode(recipe,
                                           Input(input).subspan((id % count) * n, n),
                                           Output(encoded).subspan(id * (n + header), n + header));
                        sync.arrive_and_wait();
                    }
                });
            Engine dec;
            std::vector<size_t> sizes(count);
            for (int t = 0; t <= trials; ++t)
                for (int k = 0; k < 2; ++k) {
                    next = 0;
                    bool candidate = (k + t) % 2;
#ifdef AST_MATCH_LAB
                    finder::select(candidate ? finder::jumpPair : finder::extraBits);
#else
#ifdef AST_COMPACT_TEST
                    selected = candidate && !controlOnly;
#else
                    selected = candidate;
#endif
                    warmup = !t;
                    hits = 0;
#endif
                    auto start = std::chrono::steady_clock::now();
                    sync.arrive_and_wait();
                    sync.arrive_and_wait();
                    auto ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() -
                                                                        start)
                                  .count();
                    unsigned bytes = 0;
#ifndef AST_MATCH_LAB
                    if (!t && !hits) {
                        std::fprintf(stderr,"No eligible prefix blocks for pattern=%u workers=%u\n",pattern,w);
                        std::abort();
                    }
#endif
                    for (unsigned job = 0; job < jobs; ++job) {
                        const unsigned i = job % count;
                        auto r = results[job];
                        if (!r || r.method != Method::zstd)
                            std::abort();
                        auto data = Input(encoded).subspan(job * (n + header), r.bytes);
                        auto p = reference.begin() + i * (n + header);
                        bytes += r.bytes;
                        if (!t && !k && job < count) {
                            sizes[i] = r.bytes;
                            std::copy(data.begin(), data.end(), p);
                        } else if (sizes[i] != r.bytes)
                            std::abort();
                        else if (!std::equal(data.begin(), data.end(), p))
                            std::abort();
                        if (!t) {
                            const auto d = dec.decode(data, decoded);
                            if (!d || d.bytes != n ||
                                !std::equal(decoded.begin(), decoded.end(), input.begin() + i * n))
                                std::abort();
                        }
                    }
                    if (t)
                        std::printf("%u,%u,%d,%d,%u,%.4f\n", pattern, w, t, int(candidate), bytes, ms);
                }
        }
    }
}
