#pragma once
#include <map>
// Offline experiment. Replay each verified pair in isolation, using the
// same record and reference paths as the full in-memory benchmark.
namespace gain_audit {
struct Pair {
    Id target,prior,raw=0,longest=0,price=0,hits=0,alone=0,shared=0,shortPrice=0;
};
inline void scan(const Inputs& input,const Order& disk,Pool& pool) {
    std::map<std::pair<Id,Id>,Pair> pairs;
    auto view=[&](Id i)->io::View{return input[disk[i]];};
    auto plan=ast::planBodies(disk.size(),view,limits.raw,limits.group,19,pool.size(),eng::limit,
        [&](Id i,Id j,Id start,Id source,Id raw,Id shortPrice) {
            auto a=view(i),b=view(j);
            Id end=std::min({a.size()-start,b.size()-source,Id(32768)});
            Id len=raw+9;
            while(len<end && a[start+len]==b[source+len])++len;
            Id price=ast::body::estimate(a.subspan(start,len));
            auto& p=pairs[{i,j}];
            p.shortPrice=std::max(p.shortPrice,shortPrice);
            p.target=i;p.prior=j;
            p.raw=std::max(p.raw,raw);
            p.longest=std::max(p.longest,len-9);
            p.price=std::max(p.price,price);
            ++p.hits;
        });
    std::vector<Pair> rows;
    for(auto& item:pairs)rows.push_back(item.second);
    std::vector<std::future<void>> tasks;
    std::atomic<Id> next{};
    for(auto& worker:pool)tasks.push_back(std::async(std::launch::async,[&,w=worker.get()] {
        Vec window(limits.raw),restored(limits.raw);
        auto encode=[&](Id id,Id base) {
            auto src=view(id);
            require(src.size()<=window.size()-base);
            std::copy(src.begin(),src.end(),window.begin()+base);
            auto count=base+src.size();
            auto [n,hash]=w->enc.operator()<256,true,14>(io::View(window).first(count),base,
                                                        w->buf,&plan.first.at(id));
            w->dec(io::Data(restored).first(count),base,io::View(w->buf).first(n),hash);
            require(std::equal(src.begin(),src.end(),restored.begin()+base));
            return n;
        };
        for(Id k;(k=next.fetch_add(1))<rows.size();) {
            auto& p=rows[k];
            p.alone=encode(p.target,0);
            encode(p.prior,0);
            p.shared=encode(p.target,view(p.prior).size());
        }
    }));
    for(auto& task:tasks)task.get();
    std::puts("target,prior,size,filter,hits,raw,longest,price,alone,shared,short_price");
    for(auto p:rows)std::printf("%zu,%zu,%zu,%u,%zu,%zu,%zu,%zu,%zu,%zu,%zu\n",
        disk[p.target],disk[p.prior],view(p.target).size(),unsigned(plan.first[p.target].filter),
        p.hits,p.raw,p.longest,p.price,p.alone,p.shared,p.shortPrice);
}
}
