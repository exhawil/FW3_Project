#include "ast.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <vector>
using namespace fw3::ast;
using Clock=std::chrono::steady_clock;

int main() {
    std::vector<Byte> src(1<<20),encoded(src.size()),decoded(src.size());
    std::mt19937 rng(3971);
    for(auto& x:src)x=Byte(rng());
    std::puts("filter,forward_us,inverse_us,encoded_fnv64");
    for(auto f:{Filter::delta1,Filter::delta2,Filter::delta2be,Filter::stereo}) {
        std::array<double,31> enc{},dec{};
        for(int i=-3;i<int(enc.size());++i) {
            auto a=Clock::now();
            if(!forward(f,src,encoded))return 1;
            auto b=Clock::now();
            if(!inverse(f,encoded,decoded))return 2;
            auto c=Clock::now();
            if(decoded!=src)return 3;
            if(i>=0) {
                enc[i]=std::chrono::duration<double,std::micro>(b-a).count();
                dec[i]=std::chrono::duration<double,std::micro>(c-b).count();
            }
        }
        std::uint64_t hash=14695981039346656037ULL;
        for(auto x:encoded)hash=(hash^x)*1099511628211ULL;
        std::sort(enc.begin(),enc.end());
        std::sort(dec.begin(),dec.end());
        std::printf("%u,%.3f,%.3f,%016llx\n",unsigned(f),enc[15],dec[15],(unsigned long long)hash);
    }
}
