#pragma once
// OS-independent dispatch estimates. Keep frame boundaries and destinations
// unchanged. All costs are functions of in-memory input or frame headers.
#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <numeric>
#include <span>
#include <vector>
namespace scheduling {
using std::size_t;
struct Order {
    std::vector<size_t> weight;
    // Sample 512 unaligned four-byte strings over 8 windows. High occupancy
    // indicates many distinct prefixes, usually more work for the parser.
    static unsigned occupancy(std::span<const unsigned char> p){
        if(p.size()<512)return 256;
        std::array<uint64_t,16> seen{};
        for(size_t w=0;w<8;++w){
            auto start=p.data()+(p.size()-512)*w/7;
            for(unsigned j=0;j<64;++j){
                uint32_t x;
                std::memcpy(&x,start+j*7,sizeof x);
                auto h=(x*2654435761u)>>22;
                seen[h/64]|=uint64_t(1)<<(h%64);
            }
        }
        unsigned total=0;
        for(auto x:seen)total+=std::popcount(x);
        return total;
    }
    template<class Cost> void sort(std::vector<size_t>& order,Cost cost){
        std::iota(order.begin(),order.end(),size_t(0));
        weight.resize(order.size());
        for(auto i:order)weight[i]=cost(i);
        std::sort(order.begin(),order.end(),[&](size_t a,size_t b){
            return weight[a]==weight[b]?a<b:weight[a]>weight[b];
        });
    }
    static size_t estimate(std::span<const unsigned char> p,unsigned kind){
        if(kind==42)return p.size()*32;
        unsigned score=96+occupancy(p);
        return p.size()*(kind==77?score*3/4:score);
    }
    template<class Input,class Profile>
    void compress(std::vector<size_t>& order,Input input,Profile profile){
        sort(order,[&](size_t i){auto p=input(i);return estimate(p,profile(p));});
    }
    template<class Cost>
    void restore(std::vector<size_t>& order,Cost cost){sort(order,cost);}
};

// A true return requests one worker per physical core for this encode.
// Restore keeps the full pool. No dependence on CPU ids or file names.
struct Dispatch {
    Order cost;
    std::vector<unsigned> kind;
    template<class Input,class Profile>
    bool prepare(std::vector<size_t>& order,unsigned logical,unsigned physical,Input input,Profile profile){
        std::iota(order.begin(),order.end(),size_t{});
        const auto count=order.size();
        if(logical<=1 || count<=logical)return false;
        // A small stratified screen avoids a full scan for cheap batches.
        // Cache every decision. A missed minority costs scheduling only.
        const auto samples=std::min<size_t>(16,count);
        kind.assign(count,0);
        size_t text=0,sparse=0;
        for(size_t j=0;j<samples;++j){
            const auto i=(count-1)*j/(samples-1);
            kind[i]=profile(input(i));
            text+=kind[i]==77;
            sparse+=kind[i]==42;
        }
        if(text>samples/2 || sparse==samples)return false;
        size_t general=0;
        bool varied=false;
        for(size_t i=0;i<count;++i){
            if(!kind[i])kind[i]=profile(input(i));
            general+=kind[i]==74;
            varied|=kind[i]!=kind[0];
        }
        if(varied)cost.sort(order,[&](size_t i){return Order::estimate(input(i),kind[i]);});
        return physical && logical>physical && general>=physical &&
               (count>=4*size_t(physical) || varied);
    }
};
}
