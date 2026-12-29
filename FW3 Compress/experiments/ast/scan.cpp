// Batch classification benchmark. Read little-endian lengths followed by raw
// file data, so filesystem overhead is excluded without losing file boundaries.
#include "ast.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <vector>
using namespace fw3::ast;

int main(int argc,char** argv) {
    if (argc != 2) return 2;
    std::ifstream file(argv[1],std::ios::binary|std::ios::ate);
    if (!file || file.tellg()<=0 || file.tellg() > 512*1024*1024) return 2;
    std::vector<Byte> data(static_cast<std::size_t>(file.tellg()));
    if (!file.seekg(0).read(reinterpret_cast<char*>(data.data()),data.size())) return 2;
    std::vector<Bytes> files;
    for (Bytes bytes=data; !bytes.empty();) {
        if (bytes.size()<4 || files.size()>=1000000) return 2;
        std::size_t n=0;
        for (unsigned i=0;i<4;++i) n |= std::size_t(bytes[i])<<(8*i);
        bytes=bytes.subspan(4);
        if (n>bytes.size()) return 2;
        files.push_back(bytes.first(n));
        bytes=bytes.subspan(n);
    }
    using Clock=std::chrono::steady_clock;
    std::array<double,11> ms{};
    unsigned total=0;
    for (int trial=-1;trial<int(ms.size());++trial) {
        auto start=Clock::now();
        unsigned filters=0;
        for (auto bytes:files) filters += analyze(bytes).filter != Filter::none;
        auto elapsed=std::chrono::duration<double,std::milli>(Clock::now()-start).count();
        if (trial<0) total=filters;
        else {
            if (total!=filters) return 3;
            ms[trial]=elapsed;
        }
    }
    std::sort(ms.begin(),ms.end());
    std::printf("files=%zu transformed=%u median_ms=%.4f ns_per_file=%.1f max_ms=%.4f\n",
        files.size(),total,ms[5],ms[5]*1e6/files.size(),ms.back());
}
