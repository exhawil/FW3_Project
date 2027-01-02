#pragma once
#include "stream.hpp"
namespace ast3 {
namespace resident {
struct Source {
    View data;
    uint64_t left()const{return data.size();}
    void read(Out y){
        need(y.size()<=data.size());
        if(!y.empty())std::memcpy(y.data(),data.data(),y.size());
        data=data.subspan(y.size());
    }
};
struct Borrowed:Source {
    View borrow(size_t n){
        need(n<=data.size());
        auto v=data.first(n);
        data=data.subspan(n);
        return v;
    }
};
struct Destination {
    Out data;
    uint64_t expected;
    explicit Destination(Out y):data(y),expected(y.size()){}
    void write(View x){
        need(x.size()<=data.size());
        if(!x.empty())std::memcpy(data.data(),x.data(),x.size());
        data=data.subspan(x.size());
    }
};
struct Reserved:Destination {
    void keepsPrior(){}
    using Destination::Destination;
    Out reserveGroup(size_t n){
        need(n<=data.size());
        auto slice=data.first(n);
        data=data.subspan(n);
        return slice;
    }
};
// All inputs and output spans must remain live and disjoint through flush.
template<class Team>struct Pending {
    Team& pool;
    static constexpr unsigned limit=8;
    static_assert(limit*slots<=maxJoinedJobs && slots<=256);
    unsigned queued=0;
    std::vector<Job> jobs;
    std::vector<B> local;
    struct Copy {Out to; View from;};
    std::vector<Copy> copies;
    Pending(Team& p,size_t bytes):pool(p){
        size_t n=std::min<size_t>(limit,1+(bytes-1)/groupBytes);
        jobs.reserve(n*slots);local.reserve(n*slots);
    }
    void flush(){
        if(!queued)return;
        pool.run(jobs,Islands,false,nullptr,false,false,false,local);
        for(auto c:copies)std::memcpy(c.to.data(),c.from.data(),c.from.size());
        jobs.clear();local.clear();copies.clear();queued=0;
    }
    bool hadAlias=false;
    void submit(Batch& b,const std::array<size_t,slots>& offsets,B* buf){
        if(queued && hadAlias)for(auto& j:b.jobs)if(pastKind(j.wire()[11])){flush();break;}
        hadAlias=b.count!=b.jobs.size();
        for(size_t k=0;k<b.jobs.size();++k)local.push_back(B(k));
        jobs.insert(jobs.end(),b.jobs.begin(),b.jobs.end());
        for(size_t k=0;k<b.count;k++)if(b.codes[k]&alias){
            View v=b.jobs[b.codes[k]^alias].restored;
            copies.push_back({Out(buf+offsets[k],v.size()),v});
        }
        if(++queued==limit)flush();
    }
};

// A caller owns the immutable input and private, unpublished output
// until return. A failed restore leaves the output unspecified.
template<bool borrow=true,bool directOut=true>
Counts restore(View input,Out output,auto& pool){
    auto a=uintptr_t(input.data()),b=uintptr_t(output.data());
    if(!input.empty() && !output.empty())
        need(a<=b?input.size()<=b-a:output.size()<=a-b);
    std::conditional_t<borrow,Borrowed,Source> source{input};
    std::conditional_t<directOut,Reserved,Destination> dest(output);
    Counts stats;
    if constexpr(borrow && directOut){
        if(!pool.serial() && output.size()>groupBytes){
            Pending pending{pool,output.size()};
            stats=unpack(source,dest,pending);
            pending.flush();
        }else stats=unpack(source,dest,pool);
    }else stats=unpack(source,dest,pool);
    need(dest.data.empty() && !source.left());
    return stats;
}
}
}
