#pragma once
#include <algorithm>
#include <cstddef>
#include <numeric>
#include <vector>

// Scheduling is separate from the codec. A frame's index always follows
// its input offset, even if a different worker takes it out of order.
namespace batch {
constexpr size_t extent=4u<<20;
enum class Policy { fifo, weighted, halfTail, quarterTail, halfAll, guided };
struct Frame {size_t offset,length;};
struct Plan {
    std::vector<Frame> frames;
    std::vector<size_t> order,weight;
    template<class Classify>
    void prepare(size_t size,unsigned workers,Policy policy,Classify classify){
        frames.clear();
        const size_t count=size/extent+(size%extent!=0);
        const bool weighted=policy!=Policy::fifo && workers>1 && count>1;
        bool varied=false;
        if(weighted){
            const size_t samples=std::min<size_t>(8,count);
            const auto first=classify(0,std::min(size,extent));
            for(size_t j=1;j<samples && !varied;++j){
                size_t pos=((count-1)*j/(samples-1))*extent;
                varied=classify(pos,std::min(size-pos,extent))!=first;
            }
        }
        const bool guided=policy==Policy::guided && !varied;
        size_t parts=1,tail=0;
        if(workers>1 && count>=workers){
            if(policy==Policy::halfAll){parts=2;tail=count;}
            if(policy==Policy::halfTail || policy==Policy::quarterTail || guided){
                parts=policy==Policy::quarterTail?4:2;
                tail=std::min(count,size_t(workers)/2);
            }
        }
        for(size_t i=0;i<count;++i){
            const size_t pos=i*extent,n=std::min(size-pos,extent);
            const size_t step=i<count-tail?extent:extent/parts;
            for(size_t k=0;k<n;k+=step)frames.push_back({pos+k,std::min(step,n-k)});
        }
        order.resize(frames.size());
        std::iota(order.begin(),order.end(),size_t{});
        if(!varied)return;
        weight.resize(frames.size());
        for(size_t i=0;i<frames.size();++i){
            const auto f=frames[i];
            const auto c=classify(f.offset,f.length);
            weight[i]=f.length*(c==74?8u:c==77?4u:1u);
        }
        reorder();
    }
    template<class PackedCost>
    void restore(unsigned workers,Policy policy,PackedCost cost){
        std::iota(order.begin(),order.end(),size_t{});
        if(policy==Policy::fifo || workers<=1)return;
        weight.resize(frames.size());
        for(size_t i=0;i<frames.size();++i)weight[i]=cost(i,frames[i]);
        reorder();
    }
private:
    void reorder(){
        std::sort(order.begin(),order.end(),[&](size_t a,size_t b){
            return weight[a]==weight[b]?a<b:weight[a]>weight[b];
        });
    }
};
}
