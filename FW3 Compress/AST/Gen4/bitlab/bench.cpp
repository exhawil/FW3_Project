#include "bridge.hpp"
#include "samples.hpp"
#include <memory>

namespace g4 {
constexpr u32 batch=96;
constexpr u32 routes[]{Exact,Delta,Bridge};
// Physically fill each hole, then discard exactly those bits. The fast decoder
// instead changes just the source distance on the same wire representation.
Tape expandedReference(const Envelope &e) {
    Tape out(e.n),expanded;
    Reader r{e.body};
    while(out.n<e.n) {
        const u32 literal=r.gamma()-1;
        require(literal<=e.n-out.n);
        r.emit(out,literal);
        expanded.append(out,out.n-literal,literal);
        if(out.n==e.n) break;
        u32 src=out.n-1-r.get(width(out.n));
        for(;;) {
            const u32 n=r.gamma()+minPiece-1;
            require(n<=e.n-out.n && src<out.n);
            for(u32 j=0;j<n;++j) {
                expanded.put(out.at(src++),1);
                out.put(expanded.at(expanded.n-1),1);
            }
            if(out.n==e.n || !r.get(1)) break;
            const u32 fill=r.gamma();
            require(fill<=59 && src+fill<out.n);
            expanded.append(out,src,fill);
            src+=fill;
        }
    }
    require(r.p==e.body.n);
    return out;
}
inline void verify(const Tape &x,const Packet &p) {
    const auto out=decode(p.data);
    require(x==out && out.bytes()==x.bytes());
    if(p.mode==Bridge) require(expandedReference(open(p.data))==x);
}
void index(std::span<const Tape> a,Index *dst,GpuTimes &g,bool cross) {
#if defined(G4_GPU)
    gpuIndex(a,dst,g);
    if(cross) {
        auto ref=std::make_unique<Index>();
        for(size_t i=0;i<a.size();++i) {
            cpuIndex(a[i],*ref);
            if(std::memcmp(ref.get(),dst+i,sizeof(Index))) throw std::runtime_error("GPU index mismatch");
        }
    }
#else
    (void)g;(void)cross;
    for(size_t i=0;i<a.size();++i) cpuIndex(a[i],dst[i]);
#endif
}
void checkBits() {
    require(crc32c({reinterpret_cast<const u8*>("123456789"),9})==0xe3069283);
    auto dst=std::make_unique<Index[]>(16);
    GpuTimes times;
    u32 cases=0, failures=0;
    auto reject=[&](View v) {
        try {decode(v);}
        catch(const std::runtime_error&) {++failures;return;}
        throw std::runtime_error("accepted damaged data");
    };
    auto test=[&](const Tape &x) {
        std::vector<Tape> a;
        for(u32 k=0;k<16;++k) {
            a.push_back(shifted(x,k&7,k>=8));
            require(a.back()==x);
        }
        index(a,dst.get(),times,true);
        for(u32 mode:routes) {
            Bytes ref;
            for(u32 k=0;k<a.size();++k) {
                Trace tr;
                const Packet p=links(a[k],dst[k],mode,tr);
                if(k==0) ref=p.data;
                require(p.data==ref);
                verify(x,p);
                ++cases;
            }
            reject(View(ref).first(ref.size()-1));
            for(size_t i=0;i<ref.size();i+=std::max(size_t(1),ref.size()/16)) {
                ref[i]^=u8(1<<(i%8));reject(ref);ref[i]^=u8(1<<(i%8));
            }
        }
    };
    for(u32 n:{0,1,2,7,8,13,31,32,33,63,64,65,127,257,524281,524287,524288}) test(noise(n,n+923));
    for(u32 d:{1,2,3,7,11,13,16,37,57,63,64,65,151,39653,79119}) test(repeats(d,frameBits-3,d*987));
    test(drop(180,6,301));
    test(drop(1024,1,232));
    std::printf("packed cases=%u rejected=%u\n",cases,failures);
}

void measure(const char *name,std::span<const Tape> x,bool cross) {
    const u32 count=u32(x.size());
    auto ix=std::make_unique<Index[]>(count);
    GpuTimes times;
    index(x,ix.get(),times,cross);
    u64 sum[3]{},total=0,best=0,insert=0,holes=0,noBridge=0;
    u32 wins=0;
    double ms[3]{},decodeMs=0;
    for(u32 i=0;i<count;++i) {
        total+=byteCount(x[i].n);
        Packet packets[3];
        Trace tr[3]{};
        for(u32 j=0;j<3;++j) {
            const double s=now();
            packets[j]=links(x[i],ix[i],routes[j],tr[j]);
            ms[j]+=now()-s;
            sum[j]+=packets[j].data.size();
            verify(x[i],packets[j]);
        }
        const u32 direct=packets[1].data.size()<packets[0].data.size()?1u:0u;
        noBridge+=packets[direct].data.size();
        const u32 winner=packets[2].data.size()<packets[direct].data.size()?2u:direct;
        wins+=winner==2;
        const auto &p=packets[winner];
        best+=p.data.size();
        insert+=tr[2].inserted;holes+=tr[2].repairs;
        const double s=now();
        const auto out=decode(p.data);
        decodeMs+=now()-s;
        require(out==x[i]);
    }
    std::printf("%s %llu %llu %llu %llu %llu %u\n",name,total,sum[0],sum[1],sum[2],best,wins);
    std::printf("  direct=%llu saving=%llu\n",noBridge,noBridge-best);
    std::printf("  gaps=%llu added=%llu e=%.2f/%.2f/%.2f d=%.2f gpu=%.3f/%.3f/%.3f\n",
                holes,insert,ms[0],ms[1],ms[2],decodeMs,times.upload,times.search,times.download);
}
void experiments() {
    checkBits();
    std::puts("set original exact delta bridge min wins");
    const auto old=Tape::read(load("fixture.bin",0,65536),0,frameBits);
    measure("g401",{&old,1},true);
    for(auto [step,cap]:{std::pair{128,1},{256,17},{1536,1},{1536,41}}) {
        const auto x=drop(step,cap,641);
        std::string name="lost"+std::to_string(step)+"x"+std::to_string(cap);
        measure(name.c_str(),{&x,1},true);
    }
    for(u32 i=0;i<4;++i) {
        auto a=sample(i,0,batch,9,31);
        measure(groups[i].c_str(),a,true);
    }
}
} // namespace
int main() try {
    std::setvbuf(stdout,nullptr,_IONBF,0);
#if defined(G4_GPU)
    g4::gpuStart(g4::batch);
#endif
    g4::experiments();
#if defined(G4_GPU)
    g4::gpuStop();
#endif
    std::puts("PASS");
    return 0;
} catch(const std::exception &e) {std::fprintf(stderr,"FAILED %s\n",e.what());return 1;}
