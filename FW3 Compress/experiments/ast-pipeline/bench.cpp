// Benchmark only. The engine never links the preprocessor or reads files.
#include "engine.hpp"
#include "ast.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <vector>
namespace ast=fw3::ast;
using namespace ast::engine;
using Buffer=std::vector<Byte>;
using Clock=std::chrono::steady_clock;
struct Case {
    Recipe recipe;
    const char* name;
    Engine worker;
    Engine reader;
    std::array<double,5> enc{},dec{};
    Case(Recipe r,const char* text) : recipe(r),name(text) {}
};

// Input is the same sequence of little-endian length prefixes and files
// used by ast_scan. Preprocess once, outside all timing loops.
int main(int argc,char** argv) {
    if (argc!=2) return 2;
    std::ifstream f(argv[1],std::ios::binary);
    if (!f) return 2;
    Case cases[]{{Recipe::entropy,"zstd3"},{Recipe::fast_entropy,"zstd1"},{Recipe::match,"match"},{Recipe::lz4,"lz4"}};
    Buffer source(limit),filtered(limit),frame(limit+header),restored(limit);
    std::puts("file,block,kind,filter,recipe,method,bytes,stored,encode_us,decode_us");
    unsigned file=0;
    while (f.peek()!=std::char_traits<char>::eof()) {
        Byte prefix[4];
        if (!f.read(reinterpret_cast<char*>(prefix),4)) return 2;
        std::uint32_t left=0;
        for (unsigned k=0;k<4;++k) left|=std::uint32_t(prefix[k])<<(8*k);
        auto hint=ast::Format::unknown;
        unsigned block=0;
        do {
            const auto n=std::min<std::size_t>(limit,left);
            if (!f.read(reinterpret_cast<char*>(source.data()),n)) return 2;
            Input input=Input(source).first(n);
            if (!block) hint=ast::identify(input);
            auto plan=ast::analyze(input,hint);
            if (!ast::forward(plan.filter,input,Output(filtered).first(n))) return 3;
            Input src=Input(filtered).first(n);
            for (unsigned trial=0;trial<6;++trial) {
                for (unsigned j=0;j<std::size(cases);++j) {
                    auto& c=cases[(trial+j)%std::size(cases)];
                    auto start=Clock::now();
                    auto packed=c.worker.encode(c.recipe,src,frame);
                    auto middle=Clock::now();
                    if (!packed) return 4;
                    auto result=c.reader.decode(Input(frame).first(packed.bytes),restored);
                    auto end=Clock::now();
                    if (!result || result.bytes!=n || !std::equal(src.begin(),src.end(),restored.begin())) return 5;
                    if (!trial) continue;
                    c.enc[trial-1]=std::chrono::duration<double,std::micro>(middle-start).count();
                    c.dec[trial-1]=std::chrono::duration<double,std::micro>(end-middle).count();
                    if (trial==5) {
                        std::sort(c.enc.begin(),c.enc.end());
                        std::sort(c.dec.begin(),c.dec.end());
                        std::printf("%u,%u,%u,%u,%s,%u,%zu,%zu,%.2f,%.2f\n",file,block,
                            unsigned(plan.kind),unsigned(plan.filter),c.name,unsigned(packed.method),
                            n,packed.bytes,c.enc[2],c.dec[2]);
                    }
                }
            }
            if (!ast::inverse(plan.filter,Input(restored).first(n),Output(filtered).first(n)) ||
                !std::equal(input.begin(),input.end(),filtered.begin())) return 6;
            ++block;
            left-=std::uint32_t(n);
        } while (left);
        ++file;
    }
    return f.bad() || !file ? 2 : 0;
}
