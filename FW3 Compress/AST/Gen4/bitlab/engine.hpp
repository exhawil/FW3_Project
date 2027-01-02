#pragma once
#include "archive.hpp"
#include "selection.hpp"
#include "team.hpp"
#include "gpu_usage.hpp"
#include "routing.hpp"
#if defined(G4_MIRROR)
#include "orientation.hpp"
#endif
#include <chrono>
namespace g4 {
inline double ticks() {return std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();}
struct Report {
#if defined(G4_PROFILE)
    double stages[6]{};
    u32 attempts[6]{},spend[6]{};
    u32 paths[32]{};
    u64 lengths[32]{};
#endif
#if defined(G4_ABLATE)
    EditSet policy=Joint;
    u64 changes=0,signs=0,exchange=0,adjust=0,spent=0,saved=0;
    u32 echoes=0,attempts=0;
#endif
    u64 dictionary=0,edits=0,entries=0;
    u32 plain=0,linked=0,tiers[3]{},models[32]{};
    double read=0,cross=0,cull=0,find=0,encode=0,finalize=0;
    GpuTimes gpu;
};
struct Work {
#if defined(G4_MIRROR)
    Bearing orientation;
#endif
#if defined(G4_LIFTED)
    LiftRank lift{};
    bool explore=false;
#endif
#if defined(G4_PROFILE)
    double stages[6]{};
    u32 spend[6]{};
#endif
#if defined(G4_ABLATE)
    EditSet policy=Joint;
    u32 changes=0,signs=0,exchange=0,adjust=0,spent=0,saved=0;
    bool attempt=false;
#endif
    Removal cut;
    Hint hint;
    u32 model=0;
    u32 law=0;
    u64 steps=0,entries=0;
};
struct Engine {
    Team cpu;
    Scout finder;
    Across across;
    explicit Engine(u32 threads):cpu(threads),finder(microBatch),across(groupCap){}
    static Packet commit(const Tape &base,const Tape &x,Tape b,u32 mode,Work &job) {
#if defined(G4_LIFTED)
        const u32 size=mode==Raw?x.n:b.n;
        if(job.lift.rule.valid() && job.lift.cost<1.08f*size) {
            auto trial=encodeLift(x,job.lift.rule);
            if(byteCount(trial.n)<byteCount(size)) {
                b=std::move(trial);mode=Lifted;
            }
        }
#endif
        job.model=mode;
        if(job.cut.tier) {
            bool ledger=false;
            b=wrap(job.cut,mode,mode==Raw?x:b,&ledger);
            mode=ledger?Ledger:External;
        }
#if defined(G4_MIRROR)
        if(job.orientation.rule.valid() && (mode==Raw || b.n*5>base.n*4)) {
            auto alt=turned(base,job.orientation.rule);
            if(byteCount(alt.n)<byteCount(mode==Raw?base.n:std::min(b.n,base.n))) {
                job.model=Mirrored;
                return seal(base,alt,Mirrored);
            }
        }
#endif
        if(mode==Raw || byteCount(b.n)>=byteCount(base.n)) return seal(base,base,Raw);
        return seal(base,b,mode);
    }
    static Packet compress(const Tape &base,const Tape &x,const Hits &h,Work &job) {
#if defined(G4_SAMPLE_TURN)
        if(job.orientation.strong) {
            auto b=turned(base,job.orientation.rule);
            if(b.n*256<base.n*255) {
                job.model=Mirrored;
                return seal(base,b,Mirrored);
            }
            job.orientation={};
        }
#endif
#if defined(G4_PROFILE)
        double start=ticks();
        const auto stage=[&](u32 k){const double now=ticks();job.stages[k]=now-start;start=now;};
#endif
#if defined(G4_FIRST)
        const u32 width=x.n>=1024?cadence(x,h):0;
#if defined(G4_TRUST)
        constexpr u32 preferred=G4_TRUST==7?HistTrust:Trust;
#else
        constexpr u32 preferred=Cursors;
#endif
        Tape initial;
        if(width>=4) {
#if defined(G4_TRUST)
            initial=trusted<G4_TRUST>(x,rhythm(x,width));
#else
            initial=echo(x,rhythm(x,width),62);
#endif
            if(initial.n>x.n/64 && initial.n*5<x.n*4 && x.n>=16384) {
#if defined(G4_PROFILE)
                stage(0);
#endif
                return commit(base,x,std::move(initial),preferred,job);
            }
        }
#endif
#if defined(G4_PROFILE)
        stage(0);
#endif
        Plan p;
#if defined(G4_ABLATE)
        makePlan(x,h,p,true,job.policy);
#else
        makePlan(x,h,p);
#endif
        job.steps=p.steps.size();job.entries=p.phrases.size();
#if defined(G4_PROFILE)
        stage(1);
#endif
#if defined(G4_ROUTE)
        const bool skip=quiet(x,p);
        const u32 law=skip?0:chooseLaw(x,p);
#else
        constexpr bool skip=false;
        const u32 law=chooseLaw(x,p);
#endif
        job.law=law;
#if defined(G4_PROFILE)
        stage(2);
#endif
        Tape b;
        u32 mode=Raw;
#if defined(G4_MESH)
        u32 literalBits=0;
        for(auto &m:p.phrases) literalBits+=m.literal;
        if(!skip && law && x.n>65536 && literalBits>x.n*2/3) {
#if defined(G4_CORRELATE)
            const int score=correlation(x);
            const u32 id=score>=64?10:score>=12?5:12;
#else
            const u32 id=law>=16?10:5;
#endif
#if defined(G4_ISLANDS)
            b=patchMesh(x,p,id,mode);
            if(byteCount(b.n)>=byteCount(x.n)) mode=Raw;
#else
            b=mesh(x,id);
            if(byteCount(b.n)<byteCount(x.n)) mode=Mesh;
#endif
#if defined(G4_BOTH)
            if(G4_BOTH==1 || law<16) {
                const auto refSize=byteCount(mode==Raw?x.n:b.n);
                auto ref=weave(x,p,7,false,15,nullptr,law);
                if(byteCount(ref.n)<refSize) {
                    b=std::move(ref);
                    mode=law>=16?Blended:Joined;
                }
            }
#endif
        } else
#endif
        if(!skip && (law || (!p.phrases.empty() && p.phrases[0].distance))) {
            b=weave(x,p,7,false,15,nullptr,law);
            if(byteCount(b.n)<byteCount(x.n)) mode=law>=16?Blended:law?Joined:Script;
        }
#if defined(G4_PROFILE)
        stage(3);
#endif
#if defined(G4_ROUTE)
        auto accept=[&](Tape trial,u32 tag) {
            if(byteCount(trial.n)<byteCount(mode==Raw?x.n:b.n)) {
                b=std::move(trial);mode=tag;
            }
        };
        if((mode==Raw || b.n>x.n*9/10) && x.n>=8) {
            if(job.hint.pair.gain>32.f) accept(directVotes(x,job.hint.pair),Synthetic);
            const auto a=occupancy(x);
            if(a.valid(x.n)) accept(encodeAlphabet(x,a),Vocab);
        }
#if defined(G4_FIRST)
        if(width>=4) accept(std::move(initial),preferred);
#elif defined(G4_ECHO)
        if(!skip && x.n>=1024 && (mode==Raw || b.n>x.n/80)) {
            const u32 w=cadence(x,h);
            if(w>=4) {
#if defined(G4_ABLATE)
                job.attempt=true;
                const auto start=byteCount(mode==Raw?x.n:b.n);
#endif
#if defined(G4_DUAL)
                accept(echo(x,rhythm(x,w),62),Cursors);
#else
                accept(echo(x,rhythm(x,w),2),Echo);
#endif
#if defined(G4_ABLATE)
                if(mode==Echo || mode==Cursors) job.saved=start-byteCount(b.n);
#endif
            }
        }
#endif
#endif
#if defined(G4_PROFILE)
        stage(4);
#endif
#if defined(G4_RECHECK)
        // Keep the joint parse as a candidate. A cheaper asymmetric step
        // can still spoil a better path several operations further ahead.
        if(mode<Echo && p.steps.size()>=8) {
            u32 unstable=0;
            for(auto s:p.steps) unstable+=s.a && s.b && s.a!=s.b;
#if defined(G4_SELECTIVE)
            const u32 cost=mode==Raw?x.n:b.n;
            // Rebuilding the literal model to reconsider just a few steps
            // is expensive. Spend this pass where decisions are dense.
            const bool retry=unstable>=3 && (cost<x.n*3/4 || unstable*4096>x.n);
#else
            const bool retry=unstable>=3;
#endif
            if(retry) {
                Plan other;
                makePlan(x,h,other,true,Separate);
                const auto alt=chooseLaw(x,other);
                auto trial=weave(x,other,7,false,15,nullptr,alt);
                if(byteCount(trial.n)<byteCount(mode==Raw?x.n:b.n)) {
#if defined(G4_PROFILE)
                    job.spend[5]=byteCount(mode==Raw?x.n:b.n)-byteCount(trial.n);
#endif
                    b=std::move(trial);p=std::move(other);
                    job.law=alt;job.steps=p.steps.size();job.entries=p.phrases.size();
                    mode=alt>=16?Blended:alt?Joined:Script;
                }
#if defined(G4_PROFILE)
                stage(5);
#endif
            }
        }
#endif
#if defined(G4_ABLATE)
        if(mode==Joined || mode==Blended || mode==Script) {
            u32 j=0;
            for(auto &m:p.phrases) {
                bool plus=false,minus=false,add=false,cut=false;
                auto d=m.distance;
                const auto first=j;
                for(;j<m.stop;++j) {
                    const auto s=p.steps[j];
                    plus|=s.a>s.b;minus|=s.a<s.b;add|=s.a!=0;cut|=s.b!=0;
                    job.exchange+=s.a && s.b;
                    job.adjust+=s.a && s.b && s.a!=s.b;
                    d+=s.b;d-=s.a;
                }
                job.changes+=add && cut;
                job.signs+=plus && minus;
                job.spent+=d==m.distance && plus && minus && j>first;
            }
        }
#endif
        return commit(base,x,std::move(b),mode,job);
    }
    Bytes pack(View src,Report &stats,u32 threshold=96) {
        const u32 count=framesFor(src.size());
        std::vector<Packet> frames(count);
        for(u32 at=0;at<count;at+=groupCap) {
            const double t0=ticks();
            const u32 n=std::min(groupCap,count-at);
            std::vector<Tape> x(n),base(n);
            std::vector<Work> tasks(n);
#if defined(G4_FLAT)
            std::vector<Borrowed> input(n);
            const auto part=src.subspan(size_t(at)*blockBytes,
                       std::min(src.size()-size_t(at)*blockBytes,size_t(n)*blockBytes));
            for(u32 i=0;i<n;++i) input[i]=Borrowed(part.subspan(size_t(i)*blockBytes,
                       std::min(part.size()-size_t(i)*blockBytes,size_t(blockBytes))));
#else
            cpu.work(n,[&](u32 i) {
                const size_t p=size_t(at+i)*blockBytes;
                auto b=src.subspan(p);
                base[i]=Tape::read(b,0,8*u32(std::min<size_t>(b.size(),blockBytes)));
            });
#endif
            const double t1=ticks();
            std::vector<OutsidePlan> graph(n);
            if(threshold && n>1) {
#if defined(G4_FLAT)
                across.begin(part);
                for(u32 k=0;k<n;k+=microBatch) {
                    const u32 m=std::min(microBatch,n-k);
                    const auto h=across.batch(k,m);
                    cpu.work(m,[&](u32 j) {
                        const u32 i=k+j;
                        stripPlan(input[i],std::span(input).first(i),h[j],graph[i]);
                    });
                }
#else
                const auto marks=across.run(base);
                cpu.work(n,[&](u32 i) {stripPlan(base[i],std::span(base).first(i),marks[i],graph[i]);});
#endif
            }
            const double t2=ticks();
            const auto depths=threshold?assign(graph,threshold):std::vector<u32>(n);
            auto prepare=[&](u32 i) {
#if defined(G4_FLAT)
                base[i]=Tape::read(input[i].v,0,input[i].n);
#endif
                if(depths[i]) {
                    auto &r=tasks[i].cut;
                    r=removeStrips(base[i],graph[i],depths,i,threshold);
                    x[i]=std::move(r.rest);
                    r.rest.n=x[i].n;
                } else x[i]=std::move(base[i]);
#if defined(G4_LIFTED)
                tasks[i].explore=suitableLift(x[i]);
#endif
            };
#if !defined(G4_FLAT)
            cpu.work(n,prepare);
#endif
            const double t3=ticks();
            for(u32 first=0;first<n;first+=microBatch) {
                const u32 m=std::min(microBatch,n-first);
#if defined(G4_FLAT)
                const double prep=ticks();
                cpu.work(m,[&](u32 j){prepare(first+j);});
                stats.cull+=ticks()-prep;
#endif
                const double t4=ticks();
                const auto hits=finder.run(std::span(x).subspan(first,m),{32,1,0},stats.gpu);
#if defined(G4_MIRROR)
                directions(std::span(base).subspan(first,m),std::span(x).subspan(first,m),
                           std::span(tasks).subspan(first,m),hits);
#endif
#if defined(G4_LIFTED)
                learnLifts(std::span(x).subspan(first,m),std::span(tasks).subspan(first,m));
#endif
#if defined(G4_ROUTE)
                std::vector<Hint> hints(m);
                learnPairs(std::span(x).subspan(first,m),hits,hints);
                for(u32 j=0;j<m;++j) tasks[first+j].hint=hints[j];
#endif
                const double t5=ticks();
                cpu.work(m,[&](u32 j) {
                    const u32 i=first+j;
                    const auto &original=tasks[i].cut.tier?base[i]:x[i];
#if defined(G4_ABLATE)
                    tasks[i].policy=stats.policy;
#endif
                    frames[at+i]=compress(original,x[i],hits[j],tasks[i]);
#if defined(G4_FLAT)
                    std::vector<u64>().swap(x[i].w);
                    std::vector<u64>().swap(base[i].w);
#endif
                });
                stats.find+=t5-t4;stats.encode+=ticks()-t5;
            }
            for(u32 i=0;i<n;++i) {
                const auto &w=tasks[i];
                const auto &f=frames[at+i];
                const bool shared=f.mode==External || f.mode==Ledger;
#if defined(G4_PROFILE)
                const u32 who=f.mode==Raw?Raw:w.model;
                ++stats.paths[who];stats.lengths[who]+=f.data.size();
                for(int j=0;j<6;++j) {
                    stats.stages[j]+=w.stages[j];stats.attempts[j]+=w.stages[j]>0;stats.spend[j]+=w.spend[j];
                }
#endif
#if defined(G4_ABLATE)
                stats.attempts+=w.attempt;
                if(f.mode!=Raw) {
                    stats.changes+=w.changes;stats.signs+=w.signs;
                    stats.exchange+=w.exchange;stats.adjust+=w.adjust;stats.spent+=w.spent;
                    stats.echoes+=w.model==Echo || w.model==Cursors;stats.saved+=w.saved;
                }
#endif
                if(shared) stats.dictionary+=base[i].n-x[i].n;
                ++stats.tiers[shared?w.cut.tier:0];++stats.models[w.law];
                stats.linked+=shared;
                stats.plain+=f.mode==Raw;
                stats.edits+=w.steps;stats.entries+=w.entries;
            }
            stats.read+=t1-t0;stats.cross+=t2-t1;stats.cull+=t3-t2;
        }
        const double t=ticks();
        auto result=join(frames,src.size());
        stats.finalize=ticks()-t;
        return result;
    }
};
} // namespace g4
