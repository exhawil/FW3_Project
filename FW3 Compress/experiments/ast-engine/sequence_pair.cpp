// Paired RAM restore on identical records. Sequence code is the only
// independently linked stage. Workers stay alive across alternating runs.
#include "../../AST/Gen2/src/ast/codec.hpp"
#include "avx_support.hpp"
#include <algorithm>
#include <cstdlib>
#include <atomic>
#include <barrier>
#include <chrono>
#include <fstream>
#include <thread>
#include <vector>
#include <charconv>
#include <string_view>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
extern "C" {
#include "zstd_decompress_block.h"
decltype(ZSTD_decompressBlock_internal) ast_avx_ZSTD_decompressBlock_internal;
decltype(ZSTD_decompressBlock_internal) ast_ref_ZSTD_decompressBlock_internal;
}
// Published by the start barrier, unchanged until all workers finish.
static bool candidate;
extern "C" size_t ast_dispatch_block(ZSTD_DCtx *ctx, void *out, size_t capacity, const void *src, size_t size,
                                     streaming_operation mode) {
    auto fn = candidate ? ast_avx_ZSTD_decompressBlock_internal : ast_ref_ZSTD_decompressBlock_internal;
    return fn(ctx, out, capacity, src, size, mode);
}
struct Block {
    std::vector<Byte> data;
    uint64_t hash;
    size_t pos, n;
};
int main(int argc, char **argv) {
    if (argc != 2 && argc != 3) {
        std::fprintf(
            stderr,
            "Usage: ast_sequence_pair <directory of .bin files | single file> [single-worker CPU index]\n");
        return 2;
    }
    DWORD_PTR mask = 0;
    if (argc == 3) {
        unsigned cpu = 0;
        std::string_view input(argv[2]);
        auto end = input.data() + input.size();
        auto parsed = std::from_chars(input.data(), end, cpu);
        DWORD_PTR allowed = 0, system = 0;
        if (parsed.ec != std::errc{} || parsed.ptr != end || cpu >= sizeof(mask) * 8 ||
            !GetProcessAffinityMask(GetCurrentProcess(), &allowed, &system))
            return 2;
        mask = DWORD_PTR{1} << cpu;
        if (!(allowed & mask))
            return 2;
    }
    if (!eng::detail::supportsSequenceISA())
        return 77;
    fs::path path = argv[1];
    std::vector<fs::path> files;
    if (fs::is_directory(path)) {
        for (auto &f : fs::directory_iterator(path))
            if (f.is_regular_file() && f.path().extension() == ".bin")
                files.push_back(f.path());
        std::sort(files.begin(), files.end());
    } else
        files.push_back(path);
    size_t sum = 0;
    std::vector<size_t> sizes;
    for (const auto &f : files) {
        auto n = fs::file_size(f);
        if (n > 700000000 - sum)
            return 3;
        sizes.push_back(n);
        sum += n;
    }
    if (!sum)
        return 3;
    std::vector<Byte> raw(sum), out(sum);
    size_t pos = 0;
    for (size_t i = 0; i < files.size(); ++i) {
        auto n = sizes[i];
        std::ifstream in(files[i], std::ios::binary);
        if (!in.read((char *)raw.data() + pos, n))
            return 4;
        pos += n;
    }
    std::vector<Block> blocks;
    Encoder encoder;
    size_t unit = !fs::is_directory(path) ? 4194304 : 8388608;
    std::vector<Byte> tmp(unit * 2);
    for (pos = 0; pos < sum; pos += unit) {
        size_t n = std::min(unit, sum - pos);
        auto [len, hash] = encoder({raw.data() + pos, n}, 0, tmp);
        blocks.push_back({{tmp.begin(), tmp.begin() + len}, hash, pos, n});
    }
    puts("workers,trial,candidate,ms");
    for (unsigned w : {1, 20}) {
        std::barrier sync(w + 1);
        std::atomic<unsigned> next;
        std::vector<std::jthread> pool;
        constexpr int trials = 6;
        for (unsigned i = 0; i < w; i++)
            pool.emplace_back([&] {
                if (w == 1 && mask && !SetThreadAffinityMask(GetCurrentThread(), mask))
                    std::abort();
                Decoder decoder;
                for (int t = 0; t < 2 * (trials + 1); t++) {
                    sync.arrive_and_wait();
                    for (;;) {
                        auto index = next.fetch_add(1, std::memory_order_relaxed);
                        if (index >= blocks.size())
                            break;
                        const auto &b = blocks[index];
                        decoder({out.data() + b.pos, b.n}, 0, b.data, b.hash);
                    }
                    sync.arrive_and_wait();
                }
            });
        for (int t = 0; t <= trials; t++)
            for (int k = 0; k < 2; k++) {
                candidate = (t + k) % 2;
                next = 0;
                // Stale bytes from a previous successful decode must not hide missing writes.
                std::transform(raw.begin(), raw.end(), out.begin(), [](Byte b) { return Byte(b ^ 0xff); });
                auto start = std::chrono::steady_clock::now();
                sync.arrive_and_wait();
                sync.arrive_and_wait();
                auto stop = std::chrono::steady_clock::now();
                if (raw != out)
                    std::abort();
                if (t)
                    printf("%u,%d,%d,%.4f\n", w, t, int(candidate),
                           std::chrono::duration<double, std::milli>(stop - start).count());
            }
    }
}
