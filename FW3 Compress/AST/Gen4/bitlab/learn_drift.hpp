#pragma once
#include "corridor.hpp"
namespace g4 {
struct BatchSelection {
    std::vector<const Tape*> candidates;
    std::vector<u32> rows;
    template<class W,class H> BatchSelection(std::span<Tape> base,std::span<Tape> rem,
                                         std::span<W> jobs,const H *hits) {
        for(u32 i=0;i<rem.size();++i) {
            auto &x=jobs[i].cut.tier?base[i]:rem[i];
            if(x.n<131072 || rem[i].n*32<x.n*31) continue;
#if defined(G4_SAMPLE_TURN)
            if(jobs[i].orientation.strong) continue;
#endif
            u32 total=0;
            for(u32 k=0;k<(rem[i].n+31)/32;++k) total+=hits[i].v[k]!=0;
            if(total>rem[i].n/160) continue;
            rows.push_back(i);candidates.push_back(&x);
        }
    }
};
template<class W,class H> void learnDrift(std::span<Tape> base,std::span<Tape> rem,
                                         std::span<W> jobs,const H *hits) {
    BatchSelection batch(base,rem,jobs,hits);
    if(batch.rows.empty()) return;
    DriftBatch pending(batch.candidates);
    std::vector<PathMap> map(batch.rows.size());
    pending.finish(map);
    for(u32 k=0;k<batch.rows.size();++k) {
        const auto path=corridor(map[k],batch.candidates[k]->n);
        if(path.count) jobs[batch.rows[k]].drift=std::make_unique<Corridor>(path);
    }
}
}
