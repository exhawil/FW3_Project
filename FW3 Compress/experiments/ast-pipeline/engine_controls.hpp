#pragma once
// Independent controls. Keep diagnostics and memory calibration outside
// all measured tree phases.
namespace controls {
inline void layout(const Inputs& input,const Order& disk) {
    auto plan=ast::planBodies(disk.size(),[&](Id i)->io::View{return input[disk[i]];},
                             limits.raw,limits.group,17,1,eng::limit);
    std::puts("group,slot,file,bytes,recipe,filter");
    Id j=0,g=0;
    for(auto end:plan.ends) {
        for(auto start=j;j<end;++j) {
            auto k=plan.order[j],id=disk[k];
            auto& first=plan.first[k];
            std::printf("%zu,%zu,%zu,%zu,%u,%u\n",g,j-start,id,input[id].size(),
                        unsigned(first.recipe),unsigned(first.filter));
        }
        ++g;
    }
}
// Use independent source/destination buffers larger than last-level cache.
// Each lane walks contiguous ranges with the same 1 MiB limit as Engine.
inline void memory(const Inputs& input) {
    Vec source;
    Id size=0;
    for(auto& v:input)size+=v.size();
    source.reserve(size);
    for(auto& v:input)source.insert(source.end(),v.begin(),v.end());
    Vec dest(size);
    auto blocks=(size+eng::limit-1)/eng::limit;
    std::vector<U> expected(blocks),hashes(blocks);
    auto block=[&](Id i){return io::View(source).subspan(i*eng::limit,std::min(eng::limit,size-i*eng::limit));};
    for(Id i=0;i<blocks;++i)expected[i]=Engine::digest(block(i));
    std::puts("workers,trial,bytes,copy_ms,hash_ms");
    constexpr Id lanes[]={1,4,8,12,16,20};
    for(Id trial=0;trial<7;++trial)for(Id k=0;k<6;++k) {
        Id n=lanes[(k+trial)%6];
        auto phase=[&](bool hash) {
            std::vector<std::future<void>> tasks;
            tasks.reserve(n);
            auto begin=Clock::now();
            for(Id w=0;w<n;++w)tasks.push_back(std::async(std::launch::async,[&,w] {
                for(auto i=blocks*w/n;i<blocks*(w+1)/n;++i) {
                    auto v=block(i);
                    if(hash)hashes[i]=Engine::digest(v);
                    else std::memcpy(dest.data()+i*eng::limit,v.data(),v.size());
                }
            }));
            for(auto& t:tasks)t.get();
            return ms(begin);
        };
        auto copy=phase(false);
        auto hash=phase(true);
        require(dest==source && hashes==expected);
        std::printf("%zu,%zu,%zu,%.4f,%.4f\n",n,trial,size,copy,hash);
    }
}
}
