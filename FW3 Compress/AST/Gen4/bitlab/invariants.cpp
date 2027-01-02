#include "engine.hpp"
#include "samples.hpp"
#include "duet.hpp"
#include "remote_set.hpp"
#include <numeric>
namespace g4 {
void packed(Engine &e) {
    std::vector<Tape> examples;
    for(u32 n:{0u,1u,7u,13u,31u,32u,63u,64u,2039u,8191u,frameBits-1,frameBits})
        examples.push_back(noise(n,n+441));
    for(u32 d:{1,9,37,63,65,2701,79119}) examples.push_back(repeats(d,frameBits-7,888+d));
    examples.push_back(drop(80,7,733));
    examples.push_back(drop(1299,16,733));
    auto extra=sample(1,0,5,9,31);
    examples.insert(examples.end(),extra.begin(),extra.end());
    u32 count=0;
    for(auto &x:examples) {
        std::vector<Tape> v;
        for(u32 j=0;j<16;++j) v.push_back(shifted(x,j&7,j>=8));
        GpuTimes ms;
        auto h=e.finder.run(v,{32,1,0},ms);
        std::vector<Work> jobs(v.size());
#if defined(G4_LIFTED)
        for(u32 i=0;i<v.size();++i) jobs[i].explore=suitableLift(v[i]);
        learnLifts(std::span(v),std::span(jobs));
#endif
#if defined(G4_MIRROR)
        std::vector<Tape> originals(v.size());
        directions(std::span(originals),std::span(v),std::span(jobs),h);
#endif
        std::vector<Hint> hint(v.size());
        learnPairs(v,h,hint);
        Bytes first;
        for(u32 i=0;i<v.size();++i) {
            require(v[i]==x && std::memcmp(h+i,h,sizeof(Hits))==0);
            require(hint[i].pair.a==hint[0].pair.a && hint[i].pair.b==hint[0].pair.b &&
                    hint[i].pair.truth==hint[0].pair.truth && hint[i].pair.gain==hint[0].pair.gain);
            Work &w=jobs[i];
            w.hint=hint[i];
            const auto p=e.compress(v[i],v[i],h[i],w);
            if(i==0) first=p.data;
            require(p.data==first && decode(p.data)==x);
            ++count;
        }
    }
    std::printf("origin, bad padding ignored, same index+model+file: %u\n",count);
}
void challenge(Engine &e) {
    std::mt19937_64 rng(13373233);
    auto answer=noise(91,3323);
    while(answer.n<frameBits) {
        const u32 flip=rng()%100<5;
        answer.put(tap(answer,answer.n,91)^tap(answer,answer.n,37)^flip,1);
    }
    Tape perm;
    std::array<u32,256> a{};
    std::iota(a.begin(),a.end(),0);std::shuffle(a.begin(),a.end(),rng);
    for(auto w:a) perm.put(w,8);
    for(auto *t:{&perm,&answer}) {
        auto src=t->bytes();Report st;
        const auto out=e.pack(src,st);
        require(restore(out,1)==src && out.size()<src.size());
        std::printf("discovered %u bytes %zu -> %zu\n",u32(out[2]),src.size(),out.size());
    }
    const auto original=noise(frameBits,201);
    u32 cases=0;
    for(u32 tail:{0u,1u,2u,9u,17u,61u,129u,65535u,65536u,65537u,131071u}) {
        Tape x;
        for(u32 k=0;k<5;++k) {
            x.put(rng(),k*3);
            const u32 take=frameBits-k*3;
            x.append(original,0,take);
        }
        auto more=noise(frameBits,tail+1);
        x.append(more,0,std::min(frameBits,tail*8));
        if(tail>blockBytes) x.append(original,0,(tail-blockBytes)*8);
        const auto src=x.bytes();
        Report r;
        auto b=e.pack(src,r);
        require(restore(b,1)==src && restore(b,20)==src && r.linked>0);
        auto f=b;f.pop_back();
        bool bad=false;
        try {restore(f,1);} catch(const std::runtime_error&) {bad=true;}
        require(bad);
        ++cases;
    }
    std::printf("unaligned cross-frame cases=%u\n",cases);
}
Bytes deterministic(u32 threads,const Bytes &src) {
    Engine e(threads);
    Report stats;
    auto b=e.pack(src,stats);
    require(restore(b,threads)==src);
    std::printf("threads=%u archive=%zu crc=%08x\n",threads,b.size(),crc32c(b));
    return b;
}
#if defined(G4_CONCURRENT) && defined(G4_SECTORS)
void verifyPipeline(bool save) {
    Bytes all;
    auto append=[&](const Tape &t) {
        const auto b=t.bytes();
        all.insert(all.end(),b.begin(),b.end());
    };
    for(u32 i=0;i<2*microBatch+1;++i) {
        if(i%21<5) append(noise(frameBits,58123921+i));
        else if(i%21==18) append(repeats(35,frameBits,3377+i));
        else if(i%21==19) append(duet(428393,{8,2}).data);
        else if(i%21==20) append(duet(428393,{8,2}).data);
        else append(duet(561233+i,cases[i%std::size(cases)]).data);
    }
#if defined(G4_BEYOND)
    for(u32 k=0;k<6;++k) {
        const auto part=remoteTrial(48,k%2?Density{4,4}:Density{8,2},34990121+k);
        all.insert(all.end(),part.bytes.begin(),part.bytes.end());
    }
#endif
    append(noise(72,52384));
    const auto a=deterministic(1,all);
    require(a==deterministic(20,all));
    std::vector<View> frames;
    std::vector<Sector> groups;
    require(inspect(a,frames,&groups)==all.size());
    u32 tracked=0,masks=0,across=0;
    for(auto f:frames) if(!f.empty()) {
        tracked+=f[2]==Tracked;masks+=f[2]==Masked;
        across+=f[2]==External || f[2]==Ledger;
    }
    require(tracked && masks && across && !groups.empty());
#if defined(G4_BEYOND)
    u32 clouds=0,paths=0,multi=0;
    for(auto f:frames) if(!f.empty()) {
        clouds+=f[2]==Foreign || f[2]==Spanning;
        paths+=f[2]==Guided || f[2]==SpanningGuide;
        multi+=f[2]==Spanning || f[2]==SpanningGuide;
    }
    std::printf("posterior=%u paths=%u spanning=%u\n",clouds,paths,multi);
    require(clouds && paths);
#if defined(G4_SPAN)
    require(multi);
#endif
#endif
    std::printf("tracked=%u masks=%u refs=%u groups=%zu\n",tracked,masks,across,groups.size());
    if(save) {
        require(!fs::exists("twins.bin") && !fs::exists("twins.g4b"));
        writeBytes("twins.bin",all);writeBytes("twins.g4b",a);
    }
}
#endif
#if G4_WINDOW==14 && defined(G4_FLAT)
void testTop() {
    const u32 cap=groupCap,last=cap-1;
    const u32 root=last-9;
    Bytes data(size_t(cap)*blockBytes);
    const auto source=noise(frameBits,2218637);
    auto write=[&](u32 i,const Tape &x) {
        auto b=x.bytes();require(b.size()==blockBytes);
        std::memcpy(data.data()+size_t(i)*blockBytes,b.data(),blockBytes);
    };
    write(root,source);
    for(u32 j=0;j<8;++j) {
        Tape variant(frameBits);variant.put(0,j);
        variant.append(source,0,frameBits-j);
        write(last-7+j,variant);
    }
    std::vector<Borrowed> parts(cap);
    for(u32 i=0;i<cap;++i) parts[i]=Borrowed(View(data).subspan(size_t(i)*blockBytes,blockBytes));
    Across across(groupCap);
    across.begin(data);
    const auto hits=across.batch(last-7,8);
    u32 high=0;
    for(u32 j=0;j<8;++j) {
        OutsidePlan p;
        const u32 i=last-7+j;
        stripPlan(parts[i],std::span(parts).first(i),hits[j],p);
        require(!p.path.empty() && p.path.front().source==Address(root)*frameBits);
        require(p.path.front().pos==j && p.path.front().len==frameBits-j);
        for(u32 k=0;k<words;++k) {
            const auto a=hits[j].at(k);
            if(a) {
                require(a>UINT32_MAX && a-1==Address(root)*frameBits+k*64+63-j);
                ++high;
            }
        }
    }
    require(high>8000);
    std::printf("1GiB high address hits=%u 8 shifts OK\n",high);
}
#endif
}
int main(int argc,char **argv) try {
    using namespace g4;
    std::setvbuf(stdout,nullptr,_IONBF,0);
    {Engine e(20);packed(e);challenge(e);}
    auto x=load(file(1,0),0,blockBytes*257+357);
    auto a=deterministic(1,x),b=deterministic(20,x);
    require(a==b);
#if defined(G4_CONCURRENT) && defined(G4_SECTORS)
    verifyPipeline(argc==2 && std::string(argv[1])=="save");
#endif
#if G4_WINDOW==14 && defined(G4_FLAT)
    testTop();
#endif
    std::printf("device remaining=%zu peak=%zu\n",gpuUsage.live.load(),gpuUsage.peak.load());
    require(!gpuUsage.live.load());
    std::puts("PASS");
} catch(const std::exception &e) {std::fprintf(stderr,"FAILED %s\n",e.what());return 1;}
