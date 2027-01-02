#include "archive.hpp"
#include "samples.hpp"
#include "parallel.hpp"
#include <numeric>
namespace g4 {
inline Tape shuffle(u32 w,u32 offset,u32 faults,u32 repeat) {
    const u32 n=1u<<w;
    std::vector<u32> items(n);
    std::mt19937 rng(140104+w*71+offset);
    Tape x;
    x.put(rng(),offset);
    for(u32 j=0;j<repeat;++j) {
        std::iota(items.begin(),items.end(),0);
        std::shuffle(items.begin(),items.end(),rng);
        for(u32 k=0;k<faults;++k) items[rng()%n]=rng()%n;
        for(u32 v:items) x.put(v,w);
    }
    return x;
}
struct Probe {
    u32 bytes,rule[2],rank;
    Bytes packet;
};
Probe exercise(const Tape &x,const AlphabetSamples &guess) {
    Packet best=seal(x,x,Raw);
    u32 rank=0;
    Alphabet win{};
    for(u32 i=0;i<4;++i) {
        const Alphabet a=guess.rows[i].rule;
        if(!a.valid(x.n)) continue;
        const Tape code=encodeAlphabet(x,a);
        // Also compare all loss-making candidates before discarding them.
        const auto back=decodeAlphabet(Envelope{Vocab,x.n,0,code});
        require(back==x);
        if(byteCount(code.n)>=byteCount(best.bits)) continue;
        best=seal(x,code,Vocab);
        rank=i+1;win=a;
    }
    require(decode(best.data)==x);
    return {u32(best.data.size()),{win.width,win.phase},rank,std::move(best.data)};
}
void artificial() {
    std::vector<Tape> a;
    for(u32 w:{4,5,7,8,9,11,13}) a.push_back(shuffle(w,w==8?0:w-2,0,w==8?1:3));
    for(u32 n:{1,2,4,8,12,16,32,64,128,256}) a.push_back(shuffle(8,0,n,1));
    a.push_back(noise(2048,123));
    std::vector<AlphabetSamples> guess(a.size());
    rankAlphabet(a,guess.data());
    for(u32 i=0;i<a.size();++i) {
        const auto &x=a[i];
        const auto v=exercise(x,guess[i]);
        std::printf("case%u %u bits %uB -> %uB via %u.%u k%u\n",i,x.n,byteCount(x.n),v.bytes,
                    v.rule[0],v.rule[1],v.rank);
        for(u32 j=0;j<16;++j) {
            const auto other=shifted(x,j&7,j>=8);
            require(other==x && exercise(other,guess[i]).packet==v.packet);
        }
    }
}
void run(Scout &scout,u32 g) {
    constexpr u32 n=96;
    auto x=sample(g,0,n,9,31);
    AlphabetSamples guess[n]{};
    const double t=now();
    rankAlphabet(x,guess);
    const double rank=now()-t;
    u32 old[n]{};
    Probe probe[n]{};
    GpuTimes gpu;
    auto hits=scout.run(x,{32,1,0},gpu);
    parallel(n,20,[&](u32 i) {
        Plan p;
        makePlan(x[i],hits[i],p);
        auto body=weave(x[i],p,7);
        const Packet a=body.n>=x[i].n?seal(x[i],x[i],Raw):seal(x[i],body,Weave);
        require(decode(a.data)==x[i]);
        old[i]=u32(a.data.size());
        probe[i]=exercise(x[i],guess[i]);
    });
    u64 size=0,gain=0,wins=0;
    for(u32 i=0;i<n;++i) {
        size+=probe[i].bytes;
        if(probe[i].bytes<old[i]) {++wins;gain+=old[i]-probe[i].bytes;}
    }
    std::printf("%s %llu saves=%llu wins=%llu scan=%.3f\n",groups[g].c_str(),size,gain,wins,rank);
}
}
int main() try {
    using namespace g4;
    std::setvbuf(stdout,nullptr,_IONBF,0);
    artificial();
    Scout gpu(96);
    for(u32 i=0;i<4;++i) run(gpu,i);
    std::puts("PASS");
} catch(const std::exception &e) {std::fprintf(stderr,"FAILED %s\n",e.what());return 1;}
