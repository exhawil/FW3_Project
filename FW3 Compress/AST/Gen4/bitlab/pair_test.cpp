#include "archive.hpp"
#include "samples.hpp"
#include "selection.hpp"
namespace g4 {
constexpr u32 capacity=96;
Tape latent(u32 a,u32 b,u32 noiseRate,u64 seed) {
    std::mt19937_64 rng(seed);
    Tape t(frameBits);
    while(t.n<frameBits-5) {
        const u32 flip=u32(rng()%100<noiseRate);
        t.put(t.n<a?rng():tap(t,t.n,a)^tap(t,t.n,b)^flip,1);
    }
    return t;
}
void probe(Scout &gpu,const std::vector<Tape> &x,const char *name) {
    u32 n=u32(x.size());
    PairRank ranks[capacity]{};
    const double start=now();
    pairSearch(x,ranks);
    std::printf("%s scan=%.2f first=%u,%u,%u\n",name,now()-start,ranks[0].duo.a,ranks[0].duo.b,ranks[0].duo.truth);
    u32 cost[5][capacity]{};
    for(u32 route=0;route<5;++route) {
        std::vector<Tape> y(n);
        std::vector<Answer> answer(n);
        std::vector<PairLaw> rule(n);
        const u32 mode=route<=2?0:route-2;
        const double t=now();
        parallel(n,20,[&](u32 i) {
            if(!route) {y[i]=x[i];return;}
            rule[i]=route==1?ranks[i].one:ranks[i].duo;
            answer[i]=synthesize(x[i],rule[i],mode);
            y[i]=std::move(answer[i].bits);
        });
        GpuTimes time;
        const auto h=gpu.run(y,{32,1,0},time);
        std::vector<Packet> coded(n);
        parallel(n,20,[&](u32 i) {
            Plan p;
            makePlan(y[i],h[i],p);
            const u32 law=chooseLaw(y[i],p);
            auto b=weave(y[i],p,7,false,15,nullptr,law);
            const u32 codec=law>=16?Blended:law?Joined:Script;
            if(route) b=describe(rule[i],mode,answer[i],b,codec);
            coded[i]=b.n>=x[i].n?seal(x[i],x[i],Raw):seal(x[i],b,route?Synthetic:codec);
        });
        const double t1=now();
        parallel(n,20,[&](u32 i) {
            if(route && coded[i].mode==Raw) require(mergeVotes(y[i],rule[i],mode,answer[i].count)==x[i]);
            auto a=decode(coded[i].data);
            require(a==x[i] && a.bytes()==x[i].bytes());
        });
        u64 sum=0,gain=0,wins=0;
        for(u32 i=0;i<n;++i) {
            const u32 b=u32(coded[i].data.size());cost[route][i]=b;sum+=b;
            const u32 old=route<2?cost[0][i]:std::min(cost[0][i],cost[1][i]);
            if(b<old) {gain+=old-b;++wins;}
        }
        std::printf(" %u %llu %llu %llu %.2f %.2f\n",route,sum,gain,wins,t1-t,now()-t1);
    }
    u64 a=0,b=0,c=0;
    for(u32 i=0;i<n;++i) {
        a+=cost[0][i];b+=std::min(cost[0][i],cost[1][i]);
        c+=std::min({cost[0][i],cost[1][i],cost[2][i],cost[3][i],cost[4][i]});
    }
    std::printf(" baseline=%llu one=%llu all=%llu extra=%llu\n",a,b,c,b-c);
    u32 bytes[capacity]{};
    parallel(n,20,[&](u32 i) {
        const auto payload=directVotes(x[i],ranks[i].duo);
        require(restoreVotes(Envelope{Synthetic,x[i].n,x[i].crc(),payload})==x[i]);
        const auto p=payload.n>=x[i].n?seal(x[i],x[i],Raw):seal(x[i],payload,Synthetic);
        require(decode(p.data)==x[i]);bytes[i]=u32(p.data.size());
    });
    u64 all=0,added=0,won=0;
    for(u32 i=0;i<n;++i) {
        const auto prev=std::min({cost[0][i],cost[1][i],cost[2][i],cost[3][i],cost[4][i]});
        all+=bytes[i];if(bytes[i]<prev) {added+=prev-bytes[i];++won;}
    }
    std::printf(" direct=%llu saved=%llu won=%llu\n",all,added,won);
}
}
int main() try {
    using namespace g4;
    std::setvbuf(stdout,nullptr,_IONBF,0);
    Scout gpu(capacity);
    probe(gpu,{latent(91,37,4,118),latent(117,53,13,198),latent(73,31,22,804)},"latent");
    for(u32 i=0;i<4;++i) probe(gpu,sample(i,0,capacity,9,31),groups[i].c_str());
    std::puts("PASS");
} catch(const std::exception &e) {std::fprintf(stderr,"FAILED %s\n",e.what());return 1;}
