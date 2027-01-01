#include "ast.hpp"
#include <zstd.h>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <random>
#include <string_view>
#include <vector>

using namespace fw3::ast;
using Buffer = std::vector<Byte>;
using Clock = std::chrono::steady_clock;
constexpr unsigned block = 1u<<20;

void bench(const char* name, Bytes input) {
    Buffer temp(block), packed(ZSTD_compressBound(block)), decoded(block), original(block);
    const Format hint = identify(input);
    const char* names[] = {"none","split2","split4","delta1","delta2","delta4","delta8","rgb","rgba","branch","stereo","delta2be"};
    static_assert(std::size(names)==1+unsigned(Filter::last));
    for (std::size_t pos = 0; pos < input.size(); pos += block) {
        auto src = input.subspan(pos,std::min<std::size_t>(block,input.size()-pos));
        const auto plan = analyze(src,hint);
        auto scratch = Output(temp).first(src.size());
        auto restored = Output(original).first(src.size());
        auto compress = [&](Bytes data) {
            auto n = ZSTD_compress(packed.data(),packed.size(),data.data(),data.size(),3);
            if (ZSTD_isError(n)) std::abort();
            return n;
        };
        // Measure the classifier separately from the compression path.
        auto start = Clock::now();
        unsigned verdict = 0;
        for (unsigned i=0;i<256;++i) verdict += unsigned(analyze(src,hint).filter);
        auto ns = std::chrono::duration<double,std::nano>(Clock::now()-start).count()/256;
        if (verdict != 256*unsigned(plan.filter)) std::abort();
        double ms[2][5]{}, decode[2][5]{};
        std::size_t size[2]{};
        for (int trial=0;trial<6;++trial) for (int j=0;j<2;++j) {
            int ast = j^(trial&1);
            start = Clock::now();
            auto f = ast ? analyze(src,hint).filter : Filter::none;
            if (f != Filter::none && !forward(f,src,scratch)) std::abort();
            size[ast] = compress(f == Filter::none ? src : Bytes(scratch));
            const auto elapsed = std::chrono::duration<double,std::milli>(Clock::now()-start).count();
            if (trial) ms[ast][trial-1] = elapsed;
            auto dest = f == Filter::none ? restored.data() : decoded.data();
            start = Clock::now();
            if (ZSTD_decompress(dest,src.size(),packed.data(),size[ast]) != src.size() ||
                (f != Filter::none && !inverse(f,Bytes(decoded).first(src.size()),restored))) std::abort();
            const auto dt = std::chrono::duration<double,std::milli>(Clock::now()-start).count();
            if (trial) decode[ast][trial-1] = dt;
            if (!std::equal(src.begin(),src.end(),restored.begin())) std::abort();
        }
        for (auto& row : ms) std::sort(row,row+5);
        for (auto& row : decode) std::sort(row,row+5);
        // Offline oracle only. The classifier never tries the filters.
        std::size_t best = size[0];
        unsigned bestId = 0;
        for (unsigned id=1; id <= unsigned(Filter::last); ++id) {
            if (!forward(Filter(id),src,scratch)) std::abort();
            auto bytes = compress(scratch);
            if (!inverse(Filter(id),scratch,restored) ||
                !std::equal(src.begin(),src.end(),restored.begin())) std::abort();
            if (bytes < best) { best = bytes; bestId = id; }
        }
        std::printf("%s,%zu,%zu,%u,%u,%s,%u,%.1f,%zu,%zu,%.5f,%.5f,%s,%zu,%.5f,%.5f\n",name,pos,src.size(),
            unsigned(plan.format),unsigned(plan.kind),names[unsigned(plan.filter)],plan.sampled,ns,
            size[0],size[1],ms[0][2],ms[1][2],names[bestId],best,decode[0][2],decode[1][2]);
    }
}

int main(int argc,char** argv) {
    std::puts("file,offset,bytes,format,kind,filter,sampled,classify_ns,zstd3,ast_zstd3,base_ms,ast_ms,best_filter,best_size,base_decode_ms,ast_decode_ms");
    const bool filesOnly = argc>1 && std::string_view(argv[1])=="--files-only";
    for (int arg=filesOnly ? 2 : 1;arg<argc;++arg) {
        std::ifstream file(argv[arg],std::ios::binary|std::ios::ate);
        if (!file || file.tellg()<=0 || file.tellg()>256*1024*1024) return 2;
        Buffer buf(static_cast<std::size_t>(file.tellg()));
        if (!file.seekg(0).read(reinterpret_cast<char*>(buf.data()),buf.size())) return 2;
        bench(argv[arg],buf);
    }
    if (filesOnly) return 0;
    std::mt19937 rng(1729);
    Buffer data(block);
    for (unsigned w : {2,4,8}) {
        std::uint64_t v=0;
        for (unsigned i=0;i<block;i+=w) {
            v += 1+rng()%7;
            for (unsigned j=0;j<w;++j) data[i+j]=Byte(v>>(8*j));
        }
        bench(w==2 ? "counter16" : w==4 ? "counter32" : "counter64",data);
    }
    for (unsigned w : {3,4}) {
        Byte values[4]{30,90,150,210};
        for (unsigned i=0;i<block;++i) {
            auto& x=values[i%w];
            x = Byte(x+int(rng()%5)-2);
            data[i]=x;
        }
        bench(w==3 ? "rgb-walk" : "rgba-walk",data);
    }
    for (auto& x : data) x=Byte(rng());
    bench("random",data);
    for (unsigned i=1;i<block;i+=2) data[i]=0;
    bench("low-byte",data);
}
