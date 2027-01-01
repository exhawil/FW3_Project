#pragma once
#include <array>
#include <cstddef>
#include <numeric>
#include <span>
#include <utility>
// The packet decoder remains responsible for validation. Unknown tags
// receive normal priority. Group only when the tail can use cheaper work.
namespace scheduling {
struct FinishOrder {
    // Only pay to sort for a short mixed queue with a real choice of
    // both sparse and non-sparse work. Preserve order in other cases.
    template<class Packet>
    static bool shortMixed(size_t n,size_t workers,Packet packet){
        if(workers<=1 || n<=workers || (n-1)/workers>=4)return false;
        size_t sparse=0;
        for(size_t i=0;i<n;++i){
            auto p=packet(i);
            sparse+=p.size()>=10 && p[0]==151 && p[9]==139;
        }
        return sparse>=workers/2 && n-sparse>=workers/2;
    }
    // Move at most one wave of cheap frames out of the way. Fill
    // the holes with heavy frames from the tail. No extra work array.
    template<class Packet>
    static void reserve(std::span<size_t> out,size_t workers,Packet packet){
        std::iota(out.begin(),out.end(),size_t{});
        const auto n=out.size();
        if(workers<=1 || n<=workers)return;
        auto cheap=[&](size_t i){
            auto p=packet(i);
            return p.size()>=10 && p[0]==151 && p[9]==139;
        };
        size_t left=0,right=n;
        const size_t end=n-workers;
        while(right>end){
            if(cheap(right-1)){--right;continue;}
            while(left<right && !cheap(left))++left;
            if(left==right)break;
            std::swap(out[left++],out[--right]);
        }
    }
    template<class Packet>
    static void prepare(std::span<size_t> out,size_t workers,Packet packet,bool mapFirst){
        const auto n=out.size();
        auto identity=[&]{std::iota(out.begin(),out.end(),size_t{});};
        if(workers<=1 || n<=workers){identity();return;}
        auto group=[&](size_t i)->unsigned{
            auto p=packet(i);
            if(p.size()>=10 && p[0]==151 && p[9]==139)return 2;
            return mapFirst && p.size()>=10 && p[0]==243?0:1;
        };
        std::array<size_t,3> count{};
        for(size_t i=0;i<n;++i)++count[group(i)];
        if(count[2]<workers/2 || n-count[2]<workers/2){identity();return;}
        std::array<size_t,3> pos{0,count[0],n-count[2]};
        for(size_t i=0;i<n;++i)out[pos[group(i)]++]=i;
    }
};
}
