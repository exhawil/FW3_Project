#pragma once
#include "archive.hpp"
#include "samples.hpp"
#include "selection.hpp"

namespace g4 {
struct Metrics {
    double prep=0,find=0,parse=0,code=0,joinTime=0,expand=0,encode=0;
    GpuTimes gpu;
    u32 raw=0;
    u32 rules[32]{};
};
struct Runtime {
    u32 block,workers;
#if defined(G4_DENSE)
    Scout scout;
    Runtime(u32 cap,u32 threads):block(cap),workers(threads),scout(cap) {}
#else
    std::unique_ptr<Index[]> indices;
    Runtime(u32 cap,u32 threads):block(cap),workers(threads),indices(std::make_unique<Index[]>(cap)) {
#if defined(G4_GPU)
        gpuStart(block);
#endif
    }
    Runtime(const Runtime&)=delete;
    ~Runtime() {
#if defined(G4_GPU)
        try {gpuStop();} catch(...) {}
#endif
    }
#endif
    Bytes pack(View src,Metrics &m) {
        const double begin=now();
        const u32 count=framesFor(src.size());
        std::vector<Packet> frames(count);
        std::vector<u32> rules(count);
        for(u32 i=0;i<count;i+=block) {
            const double t0=now();
            const u32 n=std::min(block,count-i);
            std::vector<Tape> x(n);
            std::vector<Plan> plan(n);
            parallel(n,workers,[&](u32 j) {
                const size_t pos=size_t(i+j)*blockBytes;
                const u32 size=u32(std::min<size_t>(blockBytes,src.size()-pos));
                x[j]=Tape::read(src.subspan(pos,size),0,8*size);
            });
            const double t1=now();
#if defined(G4_DENSE)
            const Hits *indices=scout.run(x,Policy{32,1,0},m.gpu);
#elif defined(G4_GPU)
            gpuIndex(x,indices.get(),m.gpu);
#else
            parallel(n,workers,[&](u32 j) {cpuIndex(x[j],indices[j]);});
#endif
            const double t2=now();
            parallel(n,workers,[&](u32 j) {
                makePlan(x[j],indices[j],plan[j]);
            });
            const double t3=now();
            parallel(n,workers,[&](u32 j) {
                const auto &t=x[j];
                Packet &p=frames[i+j];
#if defined(G4_ADAPT)
                const u32 law=chooseLaw(t,plan[j]);rules[i+j]=law;
                if(!law && (plan[j].phrases.empty() || !plan[j].phrases[0].distance)) {
                    p=seal(t,t,Raw);return;
                }
                const auto b=weave(t,plan[j],Refs|Edits|Residue,false,15,nullptr,law);
                p=byteCount(b.n)<byteCount(t.n)?seal(t,b,law>=16?Blended:law?Joined:Script):seal(t,t,Raw);
#else
                if(plan[j].phrases.empty() || !plan[j].phrases[0].distance) {
                    p=seal(t,t,Raw);return;
                }
                const auto b=weave(t,plan[j],Refs|Edits|Residue);
                p=byteCount(b.n)<byteCount(t.n)?seal(t,b,Weave):seal(t,t,Raw);
#endif
            });
            const double t4=now();
            m.prep+=t1-t0;m.find+=t2-t1;m.parse+=t3-t2;m.code+=t4-t3;
        }
        const double t5=now();
        for(auto &f:frames) m.raw+=f.mode==Raw;
        for(auto law:rules) ++m.rules[law];
        Bytes out=join(frames,src.size());
        m.joinTime+=now()-t5;
        m.encode=now()-begin;
        return out;
    }
};
} // namespace g4
